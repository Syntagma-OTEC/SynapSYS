/**
 * @file FirstContactStore.cpp
 * @brief Implementation of FirstContactStore.h.
 * @author SashexSRB
 */

#include "FirstContactStore.h"
#include "src/vault/AccountFiles.h"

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

FirstContactStore::FirstContactStore() : SealedAccountStore({ &FirstContactStore::pathFor, false }) {}

FirstContactStore& FirstContactStore::instance() {
    static FirstContactStore store;
    return store;
}

namespace {
    const bool kSealed = SealedStores::add([]() -> SealedAccountStore& { return FirstContactStore::instance(); });
}

void FirstContactStore::readPlain(const QJsonDocument& file) {
    const QJsonObject saved = file.object();
    // Only what is shaped right, no more than the limits: a file changed by hand is read no further.
    for (const QJsonValue& v : saved.value("hints").toArray()) {
        const QString peer = v.toString();
        if (hintOrder_.size() >= kMaxHints) break;
        if (AccountFiles::isPeerId(peer) && !hints_.contains(peer)) {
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
        if (!AccountFiles::isPeerId(r.fromUserId) || !model::ids::isDeviceId(r.fromDeviceId)
            || r.ephemeralPublicKey.size() != kKeyBytes || heldFrom(r.fromUserId))
            continue;
        held_.append(r);
    }

    emit hintsChanged();
    emit verifiedOnlyChanged(verifiedOnly_);
    emit heldChanged();
}

void FirstContactStore::clearState() {
    const bool had = !hints_.isEmpty() || verifiedOnly_ || !held_.isEmpty();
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

bool FirstContactStore::setHintDismissed(const QString& peerUserId, bool dismissed) {
    if (!isOpen() || !AccountFiles::isPeerId(peerUserId) || hints_.contains(peerUserId) == dismissed) return false;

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

std::optional<FirstContactStore::HeldRequest> FirstContactStore::heldFrom(const QString& peerKey) const {
    for (const HeldRequest& r : held_)
        if (r.fromUserId == peerKey) return r;
    return std::nullopt;
}

void FirstContactStore::hold(const HeldRequest& request) {
    if (!isOpen() || !AccountFiles::isPeerId(request.fromUserId) || !model::ids::isDeviceId(request.fromDeviceId)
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

bool FirstContactStore::setPreview(const QString& peerKey, const QString& preview) {
    for (HeldRequest& r : held_) {
        if (r.fromUserId != peerKey || r.first.isEmpty()) continue;
        r.preview = preview.left(kMaxPreviewChars);
        save();
        emit heldChanged();
        return true;
    }
    return false;
}

void FirstContactStore::setAcceptFailed(const QString& peerKey, bool failed) {
    const bool changed = failed ? !acceptFailed_.contains(peerKey) && heldFrom(peerKey) : acceptFailed_.remove(peerKey);
    if (failed && changed) acceptFailed_.insert(peerKey);
    if (changed) emit heldChanged();
}

bool FirstContactStore::drop(const QString& peerKey) {
    acceptFailed_.remove(peerKey);
    bool dropped = false;
    for (qsizetype i = held_.size() - 1; i >= 0; --i) {
        if (held_.at(i).fromUserId != peerKey) continue;
        held_.removeAt(i);
        dropped = true;
    }
    if (!dropped) return false;

    save();
    emit heldChanged();
    return true;
}

QJsonDocument FirstContactStore::writePlain() const {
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

    return QJsonDocument(QJsonObject{ { "hints", QJsonArray::fromStringList(hintOrder_) }, { "verifiedOnly", verifiedOnly_ }, { "held", held } });
}

QString FirstContactStore::pathFor(const QString& accountId) {
    return AccountFiles::accountFile(QStringLiteral("first_contact_"), accountId);
}

}
