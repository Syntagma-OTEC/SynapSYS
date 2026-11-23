/**
 * @file KeyLogStore.cpp
 * @brief Implementation of KeyLogStore.h.
 * @author SashexSRB
 */

#include "KeyLogStore.h"
#include "src/vault/LocalVault.h"

#include <sodium.h>

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>

#include <algorithm>

namespace synapsys::network {

namespace {
    QString reasonName(KeyLogStore::Reason reason) {
        switch (reason) {
            case KeyLogStore::Reason::Fork:  return QStringLiteral("fork");
            case KeyLogStore::Reason::Proof: return QStringLiteral("proof");
            case KeyLogStore::Reason::Range: return QStringLiteral("range");
        }
        return QStringLiteral("fork");
    }

    std::optional<KeyLogStore::Reason> reasonOf(const QString& name) {
        if (name == QLatin1String("fork")) return KeyLogStore::Reason::Fork;
        if (name == QLatin1String("proof")) return KeyLogStore::Reason::Proof;
        if (name == QLatin1String("range")) return KeyLogStore::Reason::Range;
        return std::nullopt;
    }

    QJsonArray hashesJson(const QList<QByteArray>& hashes) {
        QJsonArray out;
        for (const QByteArray& h : hashes) out.append(QString::fromLatin1(h.toBase64()));
        return out;
    }

    QByteArray keyOf(const QJsonValue& v) {
        const QByteArray key = QByteArray::fromBase64(v.toString().toLatin1());
        return key.size() == int(crypto_sign_PUBLICKEYBYTES) ? key : QByteArray();
    }

    /** @return Whether two heads are of one tree: the same size and root (a head signed again is the same). */
    bool sameTree(const keylog::SignedHead& a, const keylog::SignedHead& b) {
        return a.size == b.size && a.root == b.root;
    }

    /** @brief The most failed checks counted; more change nothing (the wait is at its longest long before). */
    constexpr int kMaxFailures = 1000;

    /** @brief A contradiction id as kept: 32 lower hex digits. */
    bool isContradictionId(const QString& id) {
        if (id.size() != 32) return false;
        return std::all_of(id.cbegin(), id.cend(), [](QChar c) {
            return (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
        });
    }
}

QJsonObject KeyLogStore::Contradiction::toEvidence() const {
    // Everything anyone needs to check it: the key both heads verify under, both heads, and the
    // proof the server gave between them, if it gave one.
    QJsonObject out{ { "kind", QStringLiteral("synapsys-keylog-contradiction") },
                     { "version", 1 },
                     { "serverKey", QString::fromLatin1(serverKey.toBase64()) },
                     { "reason", reasonName(reason) },
                     { "heads", QJsonArray{ held.toJson(), other.toJson() } },
                     { "foundAt", QDateTime::fromMSecsSinceEpoch(foundMs, QTimeZone::UTC).toString(Qt::ISODate) } };
    if (reason != Reason::Fork) {
        out["from"] = static_cast<double>(std::min(held.size, other.size));
        out["to"] = static_cast<double>(std::max(held.size, other.size));
        out["proof"] = hashesJson(proof);
    }
    return out;
}

KeyLogStore& KeyLogStore::instance() {
    static KeyLogStore store;
    return store;
}

void KeyLogStore::open(const QString& accountId, const QByteArray& masterKey) {
    close();
    if (masterKey.isEmpty() || pathFor(accountId).isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = QByteArray(masterKey.constData(), masterKey.size());

    const QString path = pathFor(accountId);
    if (QFile::exists(path)) {
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? LocalVault::open(masterKey_, envelope) : QByteArray();
            const QJsonObject saved = QJsonDocument::fromJson(plain).object();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

            // Only what is shaped right, no more than the limits: a file changed by hand is read no further.
            serverKey_ = keyOf(saved.value("server"));
            if (!serverKey_.isEmpty()) head_ = keylog::SignedHead::fromJson(saved.value("head"));
            if (!head_) serverKey_.clear();

            for (const QJsonValue& v : saved.value("contradictions").toArray()) {
                if (contradictions_.size() >= kMaxContradictions) break;
                const QJsonObject o = v.toObject();
                Contradiction c;
                c.serverKey = keyOf(o.value("server"));
                const auto held = keylog::SignedHead::fromJson(o.value("held"));
                const auto other = keylog::SignedHead::fromJson(o.value("other"));
                const auto reason = reasonOf(o.value("reason").toString());
                if (c.serverKey.isEmpty() || !held || !other || !reason) continue;
                c.held = *held;
                c.other = *other;
                c.reason = *reason;
                c.id = keylog::contradictionId(c.held, c.other);
                if (o.value("id").toString() != c.id) continue;

                const QJsonArray proof = o.value("proof").toArray();
                bool shaped = proof.size() <= keylog::kMaxProofHashes;
                for (const QJsonValue& h : proof) {
                    const QByteArray hash = QByteArray::fromBase64(h.toString().toLatin1());
                    shaped = shaped && hash.size() == keylog::kHashBytes;
                    if (shaped) c.proof << hash;
                }
                c.viaUserId = o.value("via").toString();
                if (!shaped || (!c.viaUserId.isEmpty() && !LocalVault::isPeerId(c.viaUserId))) continue;
                c.foundMs = o.value("at").toString().toLongLong();
                contradictions_.append(c);
            }

            for (const QJsonValue& v : saved.value("gossip").toArray()) {
                if (gossipOrder_.size() >= kMaxGossip) break;
                const QJsonObject o = v.toObject();
                const QString peer = o.value("peer").toString();
                keylog::GossipSent sent;
                sent.size = o.value("size").toString().toULongLong();
                sent.root = QByteArray::fromBase64(o.value("root").toString().toLatin1());
                sent.atMs = o.value("at").toString().toLongLong();
                if (!LocalVault::isPeerId(peer) || gossip_.contains(peer) || sent.size == 0 || sent.root.size() != keylog::kHashBytes)
                    continue;

                // The head waiting for its proof told besides, when there was one; older files have none.
                if (o.contains("xsize")) {
                    sent.extraSize = o.value("xsize").toString().toULongLong();
                    sent.extraRoot = QByteArray::fromBase64(o.value("xroot").toString().toLatin1());
                    if (sent.extraSize == 0 || sent.extraRoot.size() != keylog::kHashBytes) continue;
                }
                gossip_.insert(peer, sent);
                gossipOrder_.append(peer);
            }

            // Heads waiting for their proof belong to the head held: none without one.
            for (const QJsonValue& v : saved.value("unproven").toArray()) {
                if (!head_ || unproven_.size() >= kMaxUnprovenKept) break;
                const QJsonObject o = v.toObject();
                const auto head = keylog::SignedHead::fromJson(o.value("head"));
                if (!head || sameTree(*head, *head_)) continue;
                if (std::any_of(unproven_.cbegin(), unproven_.cend(), [&](const Unproven& u) { return sameTree(u.head, *head); }))
                    continue;
                Unproven u;
                u.head = *head;
                u.firstMs = o.value("first").toString().toLongLong();
                u.failures = std::clamp(o.value("failures").toInt(), 0, kMaxFailures);
                u.nextMs = o.value("next").toString().toLongLong();
                unproven_.append(u);
            }

            // Linked servers' heads (17g-2): one per key, never this connection's own.
            for (const QJsonValue& v : saved.value("remote").toArray()) {
                if (remote_.size() >= kMaxRemote) break;
                const QJsonObject o = v.toObject();
                const QByteArray key = keyOf(o.value("server"));
                if (key.isEmpty() || remote_.contains(key)) continue;
                QList<keylog::SignedHead> heads;
                QJsonArray saved = o.value("heads").toArray();
                if (saved.isEmpty() && o.contains("head")) saved.append(o.value("head"));
                for (const QJsonValue& h : saved) {
                    const auto head = keylog::SignedHead::fromJson(h);
                    if (head && head->verify(key) && heads.size() < kMaxRemoteHeads) heads.append(*head);
                }
                if (heads.isEmpty()) continue;
                remote_.insert(key, heads);
                remoteOrder_.append(key);
            }

            for (const QJsonValue& v : saved.value("resolved").toArray()) {
                if (resolved_.size() >= kMaxResolved) break;
                const QString id = v.toString();
                if (isContradictionId(id) && !resolved_.contains(id)) resolved_.append(id);
            }
        } catch (const std::exception& e) {
            qWarning() << "KeyLogStore: could not open the saved state:" << e.what();
        }
    }

    emit headChanged();
    emit contradictionsChanged();
    emit unprovenChanged();
}

void KeyLogStore::close() {
    const bool had = head_.has_value() || !contradictions_.isEmpty() || !unproven_.isEmpty();
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    serverKey_.clear();
    head_.reset();
    contradictions_.clear();
    gossip_.clear();
    gossipOrder_.clear();
    unproven_.clear();
    resolved_.clear();
    remote_.clear();
    remoteOrder_.clear();
    if (!had) return;

    emit headChanged();
    emit contradictionsChanged();
    emit unprovenChanged();
}

void KeyLogStore::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

std::optional<keylog::SignedHead> KeyLogStore::head(const QByteArray& serverKey) const {
    if (!head_ || serverKey.isEmpty() || serverKey != serverKey_) return std::nullopt;
    return head_;
}

void KeyLogStore::setHead(const QByteArray& serverKey, const keylog::SignedHead& head) {
    if (!isOpen() || !head.isValid() || serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)) return;
    if (head_ && *head_ == head && serverKey_ == serverKey) return;

    // Another server key (one the user accepted): what the conversations were told of the old one counts for
    // nothing, and heads of the old key's log can never be proven against the new one.
    const qsizetype waited = unproven_.size();
    if (serverKey_ != serverKey) {
        gossip_.clear();
        gossipOrder_.clear();
        unproven_.clear();
    }
    serverKey_ = serverKey;
    head_ = head;

    // A head waiting for its proof that is the one held now waits no more.
    unproven_.erase(std::remove_if(unproven_.begin(), unproven_.end(), [&head](const Unproven& u) { return sameTree(u.head, head); }),
                    unproven_.end());
    save();
    emit headChanged();
    if (unproven_.size() != waited) emit unprovenChanged();
}

std::optional<keylog::SignedHead> KeyLogStore::remoteHead(const QByteArray& serverKey) const {
    const auto it = remote_.constFind(serverKey);
    if (it == remote_.constEnd() || it->isEmpty()) return std::nullopt;
    return *std::max_element(it->cbegin(), it->cend(), [](const keylog::SignedHead& a, const keylog::SignedHead& b) { return a.size < b.size; });
}

void KeyLogStore::setRemoteHead(const QByteArray& serverKey, const keylog::SignedHead& head) {
    if (!isOpen() || !head.isValid() || serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)) return;

    // Each head proven once, the last few kept; the largest stays whatever came after it.
    QList<keylog::SignedHead>& heads = remote_[serverKey];
    if (std::any_of(heads.cbegin(), heads.cend(), [&](const keylog::SignedHead& h) { return sameTree(h, head); })) return;
    if (heads.isEmpty()) remoteOrder_.append(serverKey);
    heads.append(head);
    while (heads.size() > kMaxRemoteHeads) {
        const auto largest = std::max_element(heads.cbegin(), heads.cend(),
                                              [](const keylog::SignedHead& a, const keylog::SignedHead& b) { return a.size < b.size; });
        heads.removeAt(largest == heads.cbegin() ? 1 : 0);
    }
    while (remoteOrder_.size() > kMaxRemote) remote_.remove(remoteOrder_.takeFirst());

    save();
    emit headChanged();
}

void KeyLogStore::rebaseRemoteHead(const QByteArray& serverKey, const keylog::SignedHead& head) {
    if (!isOpen() || !head.isValid() || !remote_.contains(serverKey)) return;
    remote_.insert(serverKey, { head });
    save();
    emit headChanged();
}

QList<KeyLogStore::Contradiction> KeyLogStore::standing(const QByteArray& serverKey) const {
    QList<Contradiction> out;
    if (serverKey.isEmpty()) return out;
    for (const Contradiction& c : contradictions_)
        if (c.serverKey == serverKey) out << c;
    return out;
}

bool KeyLogStore::addContradiction(const Contradiction& c) {
    if (!isOpen() || !c.held.isValid() || !c.other.isValid() || c.serverKey.size() != int(crypto_sign_PUBLICKEYBYTES)
        || c.proof.size() > keylog::kMaxProofHashes)
        return false;

    // Once per pair of heads, whichever was held; never again once the user marked it as resolved.
    Contradiction kept = c;
    kept.id = keylog::contradictionId(c.held, c.other);
    if (resolved_.contains(kept.id)) return false;
    for (const Contradiction& existing : contradictions_)
        if (existing.id == kept.id) return false;

    contradictions_.append(kept);
    while (contradictions_.size() > kMaxContradictions) contradictions_.removeFirst();
    save();
    emit contradictionsChanged();
    return true;
}

bool KeyLogStore::resolve(const QString& id) {
    for (qsizetype i = 0; i < contradictions_.size(); ++i) {
        if (contradictions_.at(i).id != id) continue;
        contradictions_.removeAt(i);
        save();
        emit contradictionsChanged();
        return true;
    }
    return false;
}

bool KeyLogStore::acknowledge(const QString& id) {
    if (!isOpen()) return false;
    for (qsizetype i = 0; i < contradictions_.size(); ++i) {
        if (contradictions_.at(i).id != id) continue;
        contradictions_.removeAt(i);

        // Remembered, so the same two heads heard again raise nothing; the oldest marker goes first.
        resolved_.removeAll(id);
        resolved_.append(id);
        while (resolved_.size() > kMaxResolved) resolved_.removeFirst();
        save();
        emit contradictionsChanged();
        return true;
    }
    return false;
}

std::optional<keylog::GossipSent> KeyLogStore::gossipSent(const QString& peerUserId) const {
    const auto it = gossip_.constFind(peerUserId);
    if (it == gossip_.constEnd()) return std::nullopt;
    return *it;
}

void KeyLogStore::noteGossip(const QStringList& peers, const keylog::SignedHead& head, qint64 atMs,
                             const std::optional<keylog::SignedHead>& extra) {
    if (!isOpen() || !head.isValid() || peers.isEmpty()) return;

    const bool told = extra && extra->isValid();
    for (const QString& peer : peers) {
        if (!LocalVault::isPeerId(peer)) continue;
        gossip_.insert(peer, keylog::GossipSent{ head.size, head.root, atMs, told ? extra->size : 0,
                                                 told ? extra->root : QByteArray() });
        gossipOrder_.removeAll(peer);
        gossipOrder_.append(peer);
    }

    // The oldest goes first: that conversation is told again, nothing worse.
    while (gossipOrder_.size() > kMaxGossip) gossip_.remove(gossipOrder_.takeFirst());
    save();
}

QList<KeyLogStore::Unproven> KeyLogStore::unproven(const QByteArray& serverKey) const {
    if (serverKey.isEmpty() || serverKey != serverKey_) return {};
    return unproven_;
}

bool KeyLogStore::addUnproven(const QByteArray& serverKey, const keylog::SignedHead& head, qint64 nowMs, bool force) {
    if (!isOpen() || !head_ || !head.isValid() || serverKey.isEmpty() || serverKey != serverKey_) return false;
    if (sameTree(head, *head_)) return true;
    if (std::any_of(unproven_.cbegin(), unproven_.cend(), [&head](const Unproven& u) { return sameTree(u.head, head); })) return true;

    // Never one dropped for another: a head nobody follows any more could hide a key shown to one person only.
    if (unproven_.size() >= (force ? kMaxUnprovenKept : kMaxUnproven)) return false;
    unproven_.append(Unproven{ head, nowMs, 0, 0 });
    save();
    emit unprovenChanged();
    return true;
}

bool KeyLogStore::settle(const keylog::SignedHead& head) {
    const qsizetype before = unproven_.size();
    unproven_.erase(std::remove_if(unproven_.begin(), unproven_.end(), [&head](const Unproven& u) { return sameTree(u.head, head); }),
                    unproven_.end());
    if (unproven_.size() == before) return false;
    save();
    emit unprovenChanged();
    return true;
}

void KeyLogStore::noteFailure(const keylog::SignedHead& head, qint64 nowMs) {
    for (Unproven& u : unproven_) {
        if (!sameTree(u.head, head)) continue;
        u.failures = std::min(u.failures + 1, kMaxFailures);
        u.nextMs = nowMs + keylog::retryDelayMs(u.failures);
        save();
        emit unprovenChanged();
        return;
    }
}

void KeyLogStore::makeDue() {
    bool changed = false;
    for (Unproven& u : unproven_) {
        changed = changed || u.nextMs != 0;
        u.nextMs = 0;
    }
    if (changed) save();
}

void KeyLogStore::save() const {
    if (!isOpen()) return;

    QJsonArray contradictions;
    for (const Contradiction& c : contradictions_) {
        contradictions.append(QJsonObject{ { "id", c.id },
                                           { "server", QString::fromLatin1(c.serverKey.toBase64()) },
                                           { "held", c.held.toJson() },
                                           { "other", c.other.toJson() },
                                           { "reason", reasonName(c.reason) },
                                           { "proof", hashesJson(c.proof) },
                                           { "via", c.viaUserId },
                                           { "at", QString::number(c.foundMs) } });
    }
    QJsonArray gossip;
    for (const QString& peer : gossipOrder_) {
        const keylog::GossipSent& sent = gossip_[peer];
        QJsonObject o{ { "peer", peer },
                       { "size", QString::number(sent.size) },
                       { "root", QString::fromLatin1(sent.root.toBase64()) },
                       { "at", QString::number(sent.atMs) } };
        if (sent.extraSize != 0) {
            o["xsize"] = QString::number(sent.extraSize);
            o["xroot"] = QString::fromLatin1(sent.extraRoot.toBase64());
        }
        gossip.append(o);
    }
    QJsonArray unproven;
    for (const Unproven& u : unproven_) {
        unproven.append(QJsonObject{ { "head", u.head.toJson() },
                                     { "first", QString::number(u.firstMs) },
                                     { "failures", u.failures },
                                     { "next", QString::number(u.nextMs) } });
    }
    QJsonObject root{ { "contradictions", contradictions },
                      { "gossip", gossip },
                      { "unproven", unproven },
                      { "resolved", QJsonArray::fromStringList(resolved_) } };
    QJsonArray remote;
    for (const QByteArray& key : remoteOrder_) {
        QJsonArray heads;
        for (const keylog::SignedHead& h : remote_.value(key)) heads.append(h.toJson());
        remote.append(QJsonObject{ { "server", QString::fromLatin1(key.toBase64()) }, { "heads", heads } });
    }
    if (!remote.isEmpty()) root["remote"] = remote;
    if (head_) {
        root["server"] = QString::fromLatin1(serverKey_.toBase64());
        root["head"] = head_->toJson();
    }

    // Losing a save costs a head checked again, or a conversation told again; a contradiction found
    // again is kept again.
    try {
        QByteArray plain = QJsonDocument(root).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "KeyLogStore: could not save:" << e.what();
    }
}

QString KeyLogStore::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("key_log_"), accountId);
}

}
