/**
 * @file FirstContactStore.cpp
 * @brief Implementation of FirstContactStore.h.
 * @author SashexSRB
 */

#include "FirstContactStore.h"
#include "src/vault/LocalVault.h"

#include <sodium.h>

#include <QDebug>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace synapsys::network {

namespace {
    /** @brief An X25519 public key's size. */
    constexpr int kKeyBytes = 32;
}

FirstContactStore& FirstContactStore::instance() {
    static FirstContactStore store;
    return store;
}

void FirstContactStore::open(const QString& accountId, const QByteArray& masterKey) {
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
            for (const QJsonValue& v : saved.value("hints").toArray()) {
                const QString peer = v.toString();
                if (hintOrder_.size() >= kMaxHints) break;
                if (LocalVault::isPeerId(peer) && !hints_.contains(peer)) {
                    hints_.insert(peer);
                    hintOrder_.append(peer);
                }
            }
            verifiedOnly_ = saved.value("verifiedOnly").toBool(false);

            for (const QJsonValue& v : saved.value("held").toArray()) {
                if (held_.size() >= kMaxHeld) break;
                const QJsonObject o = v.toObject();
                HeldRequest r;
                r.fromUserId = o.value("from").toString();
                r.fromDeviceId = o.value("device").toString();
                r.ephemeralPublicKey = QByteArray::fromBase64(o.value("eph").toString().toLatin1());
                r.spkKeyId = o.value("spk").toString().toLongLong();
                r.hasOpk = o.contains("opk");
                r.opkKeyId = o.value("opk").toString().toLongLong();
                r.receivedMs = o.value("at").toString().toLongLong();
                r.ephemeral = o.value("ephemeral").toBool(false);
                r.replaces = o.value("replaces").toBool(false);
                r.first = o.value("first").toObject();
                r.preview = o.value("preview").toString().left(kMaxPreviewChars);
                r.firstTooLarge = o.value("big").toBool(false);
                if (QJsonDocument(r.first).toJson(QJsonDocument::Compact).size() > kMaxFirstBytes) r.first = QJsonObject();
                if (!LocalVault::isPeerId(r.fromUserId) || !model::ids::isDeviceId(r.fromDeviceId)
                    || r.ephemeralPublicKey.size() != kKeyBytes || heldFrom(r.fromUserId))
                    continue;
                held_.append(r);
            }
        } catch (const std::exception& e) {
            qWarning() << "FirstContactStore: could not open the saved state:" << e.what();
        }
    }

    emit hintsChanged();
    emit verifiedOnlyChanged(verifiedOnly_);
    emit heldChanged();
}

void FirstContactStore::close() {
    const bool had = !hints_.isEmpty() || verifiedOnly_ || !held_.isEmpty();
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    hints_.clear();
    hintOrder_.clear();
    verifiedOnly_ = false;
    held_.clear();
    acceptFailed_.clear();
    if (!had) return;

    emit hintsChanged();
    emit verifiedOnlyChanged(false);
    emit heldChanged();
}

void FirstContactStore::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

bool FirstContactStore::setHintDismissed(const QString& peerUserId, bool dismissed) {
    if (!isOpen() || !LocalVault::isPeerId(peerUserId) || hints_.contains(peerUserId) == dismissed) return false;

    if (dismissed) {
        hints_.insert(peerUserId);
        hintOrder_.append(peerUserId);

        // The oldest dismissal goes first: its banner shows again, nothing worse.
        while (hintOrder_.size() > kMaxHints) hints_.remove(hintOrder_.takeFirst());
    } else {
        hints_.remove(peerUserId);
        hintOrder_.removeAll(peerUserId);
    }

    save();
    emit hintsChanged();
    return true;
}

bool FirstContactStore::setVerifiedOnly(bool on) {
    if (!isOpen() || verifiedOnly_ == on) return false;

    verifiedOnly_ = on;
    save();
    emit verifiedOnlyChanged(on);
    return true;
}

std::optional<FirstContactStore::HeldRequest> FirstContactStore::heldFrom(const QString& userId) const {
    for (const HeldRequest& r : held_)
        if (r.fromUserId == userId) return r;
    return std::nullopt;
}

void FirstContactStore::hold(const HeldRequest& request) {
    if (!isOpen() || !LocalVault::isPeerId(request.fromUserId) || !model::ids::isDeviceId(request.fromDeviceId)
        || request.ephemeralPublicKey.size() != kKeyBytes)
        return;

    // One per person, the newest; beyond the limit the oldest goes. A first message too large is not kept.
    for (qsizetype i = held_.size() - 1; i >= 0; --i)
        if (held_.at(i).fromUserId == request.fromUserId) held_.removeAt(i);
    HeldRequest kept = request;
    if (QJsonDocument(kept.first).toJson(QJsonDocument::Compact).size() > kMaxFirstBytes) {
        kept.first = QJsonObject();
        kept.firstTooLarge = true;
    }
    kept.preview = kept.preview.left(kMaxPreviewChars);
    held_.append(kept);
    while (held_.size() > kMaxHeld) held_.removeFirst();

    save();
    emit heldChanged();
}

bool FirstContactStore::setPreview(const QString& userId, const QString& preview) {
    for (HeldRequest& r : held_) {
        if (r.fromUserId != userId || r.first.isEmpty()) continue;
        r.preview = preview.left(kMaxPreviewChars);
        save();
        emit heldChanged();
        return true;
    }
    return false;
}

void FirstContactStore::setAcceptFailed(const QString& userId, bool failed) {
    const bool changed = failed ? !acceptFailed_.contains(userId) && heldFrom(userId) : acceptFailed_.remove(userId);
    if (failed && changed) acceptFailed_.insert(userId);
    if (changed) emit heldChanged();
}

bool FirstContactStore::drop(const QString& userId) {
    acceptFailed_.remove(userId);
    bool dropped = false;
    for (qsizetype i = held_.size() - 1; i >= 0; --i) {
        if (held_.at(i).fromUserId != userId) continue;
        held_.removeAt(i);
        dropped = true;
    }
    if (!dropped) return false;

    save();
    emit heldChanged();
    return true;
}

void FirstContactStore::save() const {
    if (!isOpen()) return;

    QJsonArray held;
    for (const HeldRequest& r : held_) {
        QJsonObject o{ { "from", r.fromUserId }, { "device", r.fromDeviceId },
                       { "eph", QString::fromLatin1(r.ephemeralPublicKey.toBase64()) },
                       { "spk", QString::number(r.spkKeyId) }, { "at", QString::number(r.receivedMs) } };
        if (r.hasOpk) o["opk"] = QString::number(r.opkKeyId);
        if (r.ephemeral) o["ephemeral"] = true;
        if (r.replaces) o["replaces"] = true;
        if (!r.first.isEmpty()) o["first"] = r.first;
        if (!r.preview.isEmpty()) o["preview"] = r.preview;
        if (r.firstTooLarge) o["big"] = true;
        held.append(o);
    }

    // Losing a save costs a banner shown again or a request asked about again, never a message.
    try {
        QByteArray plain = QJsonDocument(QJsonObject{ { "hints", QJsonArray::fromStringList(hintOrder_) },
                                                      { "verifiedOnly", verifiedOnly_ },
                                                      { "held", held } }).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "FirstContactStore: could not save:" << e.what();
    }
}

QString FirstContactStore::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("first_contact_"), accountId);
}

}
