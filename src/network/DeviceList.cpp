#include "DeviceList.h"

#include "DmPeerIdentityStore.h"
#include "LocalVault.h"
#include "PeerRef.h"
#include "src/shared/SecureProtocol.h"

#include <sodium.h>

#include <QJsonArray>
#include <QSet>

#include <algorithm>
#include <exception>

namespace synapsys::network {

namespace {
    /** @brief A user id as servers write them: canonical decimal, not zero. */
    bool isUserId(const QString& id) {
        bool ok = false;
        const qulonglong value = id.toULongLong(&ok);
        return ok && value != 0 && QString::number(value) == id;
    }

    QList<QByteArray> asBytes(const QStringList& ids) {
        QList<QByteArray> out;
        out.reserve(ids.size());
        for (const QString& id : ids) out << id.toLatin1();
        return out;
    }

    /** @brief A version as JSON carries it: an integer in 1..2^32-1. */
    std::optional<quint32> strictVersion(const QJsonValue& value) {
        if (!value.isDouble()) return std::nullopt;
        const double v = value.toDouble();
        if (v < 1 || v > 4294967295.0 || v != static_cast<double>(static_cast<qint64>(v))) return std::nullopt;
        return static_cast<quint32>(v);
    }

    /** @brief The cache entry as the peers store keeps it: {version, ids, signature}. */
    QJsonObject cacheEntry(const DeviceList& list) {
        QJsonObject obj;
        obj["version"] = static_cast<double>(list.version);
        obj["ids"] = QJsonArray::fromStringList(list.ids);
        obj["signature"] = QString::fromLatin1(list.signature.toBase64());
        return obj;
    }
}

QStringList DeviceList::sorted(QStringList ids) {
    // Device ids are lower-case hex, so this is byte order, as the server sorts.
    std::sort(ids.begin(), ids.end());
    return ids;
}

bool DeviceList::isWellFormed(bool requireSignature) const {
    if (version < 1) return false;
    if (ids.isEmpty() || ids.size() > kMaxDevices) return false;

    for (int i = 0; i < ids.size(); ++i) {
        if (!LocalVault::isDeviceId(ids.at(i))) return false;
        if (i > 0 && !(ids.at(i - 1) < ids.at(i))) return false;   // sorted and unique
    }

    if (requireSignature && signature.size() != crypto_sign_BYTES) return false;
    return true;
}

QByteArray DeviceList::message(const QByteArray& serverIdentityKey, const QString& userId) const {
    return deviceListMessage(serverIdentityKey, userId.toLatin1(), version, asBytes(ids));
}

bool DeviceList::sign(const QByteArray& identitySignPrivateKey, const QByteArray& serverIdentityKey,
                      const QString& userId) {
    signature.clear();
    ids = sorted(ids);

    if (!isWellFormed(false) || identitySignPrivateKey.size() != crypto_sign_SECRETKEYBYTES
        || serverIdentityKey.size() != crypto_sign_PUBLICKEYBYTES || !isUserId(userId))
        return false;

    const QByteArray msg = message(serverIdentityKey, userId);
    QByteArray sig(crypto_sign_BYTES, 0);
    crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                         reinterpret_cast<const unsigned char*>(msg.constData()),
                         static_cast<unsigned long long>(msg.size()),
                         reinterpret_cast<const unsigned char*>(identitySignPrivateKey.constData()));
    signature = sig;
    return true;
}

bool DeviceList::verify(const QByteArray& identitySignPublicKey, const QByteArray& serverIdentityKey,
                        const QString& userId) const {
    if (!isWellFormed(true) || identitySignPublicKey.size() != crypto_sign_PUBLICKEYBYTES
        || serverIdentityKey.size() != crypto_sign_PUBLICKEYBYTES || !isUserId(userId))
        return false;

    const QByteArray msg = message(serverIdentityKey, userId);
    return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(signature.constData()),
                                       reinterpret_cast<const unsigned char*>(msg.constData()),
                                       static_cast<unsigned long long>(msg.size()),
                                       reinterpret_cast<const unsigned char*>(identitySignPublicKey.constData())) == 0;
}

QJsonObject DeviceList::toJson() const {
    QJsonObject obj;
    obj["version"] = static_cast<double>(version);
    obj["devices"] = QJsonArray::fromStringList(ids);
    obj["signature"] = QString::fromLatin1(signature.toBase64());
    return obj;
}

std::optional<DeviceList> DeviceList::fromJson(const QJsonObject& obj) {
    const std::optional<quint32> version = strictVersion(obj.value("version"));
    if (!version) return std::nullopt;

    const QJsonValue devices = obj.value("devices");
    if (!devices.isArray()) return std::nullopt;
    const QJsonArray arr = devices.toArray();
    if (arr.isEmpty() || arr.size() > kMaxDevices) return std::nullopt;

    DeviceList list;
    list.version = *version;
    for (const QJsonValue& v : arr) {
        if (!v.isString()) return std::nullopt;
        list.ids << v.toString();
    }

    const QJsonValue sig = obj.value("signature");
    if (!sig.isString()) return std::nullopt;
    auto decoded = QByteArray::fromBase64Encoding(sig.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) return std::nullopt;
    list.signature = *decoded;

    // Sorted as received, not sorted here: a list out of order is not the one signed.
    if (!list.isWellFormed(true)) return std::nullopt;
    return list;
}

// --- Cache ------------------------------------------------------------------------

std::optional<DeviceList> DeviceList::cached(const QString& ownAccountId, const QString& userId,
                                             const QByteArray& masterKey) {
    const QJsonObject entry = DmPeerIdentityStore::deviceListEntry(ownAccountId, userId, masterKey);
    if (entry.isEmpty()) return std::nullopt;

    // Kept as {version, ids, signature}; read as strictly as a frame.
    QJsonObject asFrame;
    asFrame["version"] = entry.value("version");
    asFrame["devices"] = entry.value("ids");
    asFrame["signature"] = entry.value("signature");
    return fromJson(asFrame);
}

DeviceList::Update DeviceList::remember(const QString& ownAccountId, const QString& userId,
                                        const QByteArray& masterKey, const DeviceList& verified) {
    Update out;
    // Kept under the person's store key: a userId here, or r<tag>-<userId> for someone on a linked server (17g-2).
    if (!verified.isWellFormed(true) || !peer::isKey(userId)) return out;

    const std::optional<DeviceList> held = cached(ownAccountId, userId, masterKey);

    if (held) {
        if (verified.version < held->version) {
            out.status = Update::Status::Stale;
            return out;
        }
        if (verified.version == held->version) {
            out.status = verified.ids == held->ids ? Update::Status::Same : Update::Status::Conflict;
            return out;
        }

        const QSet<QString> before(held->ids.cbegin(), held->ids.cend());
        const QSet<QString> after(verified.ids.cbegin(), verified.ids.cend());
        for (const QString& id : verified.ids) if (!before.contains(id)) out.added << id;
        for (const QString& id : held->ids) if (!after.contains(id)) out.removed << id;
        out.status = Update::Status::Newer;
    } else {
        out.added = verified.ids;
        out.status = Update::Status::First;
    }

    try {
        DmPeerIdentityStore::setDeviceListEntry(ownAccountId, userId, masterKey, cacheEntry(verified));
    } catch (const std::exception&) {
        return Update{};
    }
    return out;
}

void DeviceList::forget(const QString& ownAccountId, const QString& userId, const QByteArray& masterKey) {
    try {
        DmPeerIdentityStore::setDeviceListEntry(ownAccountId, userId, masterKey, QJsonObject());
    } catch (const std::exception&) {
    }
}

DeviceList::Room DeviceList::roomFor(const QStringList& ids, const QHash<QString, qint64>& lastActive, int maxDevices,
                                     const QString& self) {
    Room room;
    if (ids.size() < maxDevices) return room;
    room.needed = true;

    // Exactly full, or the server would refuse it; and never this device.
    if (ids.size() > maxDevices) {
        room.possible = false;
        return room;
    }
    qint64 oldest = 0;
    for (const QString& id : ids) {
        if (id == self) continue;
        const qint64 seen = std::max<qint64>(0, lastActive.value(id, 0));
        if (room.removed.isEmpty() || seen < oldest || (seen == oldest && id < room.removed)) {
            room.removed = id;
            oldest = seen;
        }
    }
    room.possible = !room.removed.isEmpty();
    return room;
}

} // namespace synapsys::network
