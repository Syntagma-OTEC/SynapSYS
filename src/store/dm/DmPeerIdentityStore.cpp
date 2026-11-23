#include "DmPeerIdentityStore.h"

#include "src/vault/LocalVault.h"
#include "src/shared/IdentityFingerprint.h"
#include "src/shared/SecureProtocol.h"
#include "src/shared/UsernamePolicy.h"

#include <sodium.h>

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRecursiveMutex>

#include <atomic>
#include <exception>

namespace synapsys::network {

namespace {
    /** @brief A peers file was found that no longer opens, and was set aside; see takeDamaged(). */
    std::atomic<bool> g_peersDamaged{false};

    QByteArray b64(const QJsonObject& obj, const char* key) {
        return QByteArray::fromBase64(obj[QLatin1String(key)].toString().toLatin1());
    }

    QString toB64(const QByteArray& raw) {
        return QString::fromLatin1(raw.toBase64());
    }

    /** @brief The whole peer map, unsealed. Empty if there is no file yet. */
    QJsonObject readPeers(const QString& path, const QByteArray& masterKey) {
        if (!QFile::exists(path)) return QJsonObject();

        const QJsonObject envelope = LocalVault::readJson(path);
        if (!envelope.contains("cipher")) return QJsonObject();

        QByteArray plain;
        try {
            plain = LocalVault::open(masterKey, envelope);
        } catch (const std::exception& e) {
            // Bit rot, or somebody's hand: kept apart, as set-aside stores are,
            // rather than lost, and not a reason for every sign-in to fail.
            qWarning() << "DM: the pinned peers could not be opened and were set aside:" << e.what();
            const QString aside = path + QStringLiteral(".unreadable-")
                                + QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddhhmmss"));
            if (!QFile::rename(path, aside)) qWarning() << "DM: could not set the damaged peers file aside";
            g_peersDamaged = true;
            return QJsonObject();
        }

        QJsonObject peers = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        return peers;
    }

    void writePeers(const QString& path, const QByteArray& masterKey, const QJsonObject& peers) {
        QByteArray plain = QJsonDocument(peers).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(path, envelope);
    }
}

DmPeerIdentityStore::Trust DmPeerIdentityStore::check(const QString& ownAccountId,
                                                      const QString& peerUserId,
                                                      const QByteArray& masterKey,
                                                      const QByteArray& dhPublicKey,
                                                      const QByteArray& signPublicKey)
{
    const PeerIdentity held = load(ownAccountId, peerUserId, masterKey);
    if (!held.isValid()) return Trust::FirstContact;

    // Both halves are compared: substituting only the DH key is enough to read
    // messages, and only the signing key is enough to forge prekeys.
    if (held.dhPublicKey == dhPublicKey && held.signPublicKey == signPublicKey)
        return Trust::Match;

    return Trust::Changed;
}

void DmPeerIdentityStore::pin(const QString& ownAccountId,
                              const QString& peerUserId,
                              const QByteArray& masterKey,
                              const QByteArray& dhPublicKey,
                              const QByteArray& signPublicKey,
                              const QString& name)
{
    const QString path = pathFor(ownAccountId);
    QJsonObject peers = readPeers(path, masterKey);

    QJsonObject entry;
    entry["dhPublicKey"]   = toB64(dhPublicKey);
    entry["signPublicKey"] = toB64(signPublicKey);
    if (!name.isEmpty()) entry["name"] = name;

    // Keep the original first-seen when re-pinning, so the UI can still say how
    // long this conversation has been going even after a key change.
    const QJsonObject previous = peers[peerUserId].toObject();
    entry["firstSeenMs"] = previous.contains("firstSeenMs")
        ? previous["firstSeenMs"]
        : QJsonValue(QString::number(QDateTime::currentMSecsSinceEpoch()));

    // Never carried over: whatever was confirmed out of band was confirmed
    // about the key that has just been replaced.
    entry["verified"] = false;

    // The last device list goes with the keys that signed it: kept for the
    // same keys, dropped for new ones (a list signed by the old key says
    // nothing about the new identity).
    if (b64(previous, "dhPublicKey") == dhPublicKey && b64(previous, "signPublicKey") == signPublicKey
        && previous.contains("devices"))
        entry["devices"] = previous["devices"];

    peers[peerUserId] = entry;
    writePeers(path, masterKey, peers);
}

DmPeerIdentityStore::PeerIdentity DmPeerIdentityStore::load(const QString& ownAccountId,
                                                            const QString& peerUserId,
                                                            const QByteArray& masterKey)
{
    PeerIdentity out;

    const QJsonObject peers = readPeers(pathFor(ownAccountId), masterKey);
    if (!peers.contains(peerUserId)) return out;

    const QJsonObject entry = peers[peerUserId].toObject();
    out.dhPublicKey   = b64(entry, "dhPublicKey");
    out.signPublicKey = b64(entry, "signPublicKey");
    out.firstSeenMs   = entry["firstSeenMs"].toString().toLongLong();
    out.verified      = entry["verified"].toBool(false);
    if (out.verified) {
        out.verifiedBy   = entry["verifiedBy"].toString().left(16);
        out.verifiedAtMs = entry["verifiedAtMs"].toString().toLongLong();
        const QString fp = entry["linkServerFp"].toString();
        if (fp.size() == 32 && QByteArray::fromHex(fp.toLatin1()).toHex() == fp.toLatin1()) out.linkServerFp = fp;
    }
    return out;
}

void DmPeerIdentityStore::setVerified(const QString& ownAccountId,
                                      const QString& peerUserId,
                                      const QByteArray& masterKey,
                                      bool verified,
                                      const QString& by)
{
    const QString path = pathFor(ownAccountId);
    QJsonObject peers = readPeers(path, masterKey);
    if (!peers.contains(peerUserId)) return;

    QJsonObject entry = peers[peerUserId].toObject();
    const bool was = entry["verified"].toBool(false);
    entry["verified"] = verified;

    // How and when, while it holds: set when it becomes verified (or says how again), gone with it.
    if (!verified) {
        entry.remove("verifiedBy");
        entry.remove("verifiedAtMs");
        entry.remove("linkServerFp");
    } else if (!was || !by.isEmpty()) {
        entry["verifiedAtMs"] = QString::number(QDateTime::currentMSecsSinceEpoch());
        if (by.isEmpty()) entry.remove("verifiedBy");
        else entry["verifiedBy"] = by;
    }
    peers[peerUserId] = entry;

    writePeers(path, masterKey, peers);
}

void DmPeerIdentityStore::setLinkServer(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                        const QString& serverFpHex) {
    // Only what reads back as itself: 16 bytes as lower-case hex.
    if (serverFpHex.size() != 32 || QByteArray::fromHex(serverFpHex.toLatin1()).toHex() != serverFpHex.toLatin1()) return;

    const QString path = pathFor(ownAccountId);
    QJsonObject peers = readPeers(path, masterKey);
    if (!peers.contains(peerUserId)) return;

    QJsonObject entry = peers[peerUserId].toObject();
    if (!entry["verified"].toBool(false) || entry["linkServerFp"].toString() == serverFpHex) return;
    entry["linkServerFp"] = serverFpHex;
    peers[peerUserId] = entry;
    writePeers(path, masterKey, peers);
}

bool DmPeerIdentityStore::nameTakenByAnother(const QString& ownAccountId, const QString& peerUserId,
                                             const QByteArray& masterKey, const QString& name) {
    if (name.isEmpty()) return false;

    // Compared by how the names look, not by their letters: a name that
    // only passes for one talked to before is the same trick as the same name.
    const QString key = utils::lookAlikeKey(name);
    if (key.isEmpty()) return false;

    const QJsonObject peers = readPeers(pathFor(ownAccountId), masterKey);
    for (auto it = peers.constBegin(); it != peers.constEnd(); ++it) {
        if (it.key() == peerUserId) continue;
        if (utils::lookAlikeKey(it.value().toObject().value("name").toString()) == key) return true;
    }
    return false;
}

void DmPeerIdentityStore::noteName(const QString& ownAccountId, const QString& peerUserId,
                                   const QByteArray& masterKey, const QString& name) {
    if (name.isEmpty()) return;

    const QString path = pathFor(ownAccountId);
    QJsonObject peers = readPeers(path, masterKey);
    if (!peers.contains(peerUserId)) return;

    QJsonObject entry = peers[peerUserId].toObject();
    if (entry.value("name").toString() == name) return;
    entry["name"] = name;
    peers[peerUserId] = entry;
    writePeers(path, masterKey, peers);
}

QString DmPeerIdentityStore::safetyNumber(const crypto::DmAddress& own,
                                          const QByteArray& ownDhPublicKey,
                                          const QByteArray& ownSignPublicKey,
                                          const crypto::DmAddress& peer,
                                          const QByteArray& peerDhPublicKey,
                                          const QByteArray& peerSignPublicKey)
{
    // One person: where they are, who they are there, and their keys, each framed.
    const auto person = [](const crypto::DmAddress& who, const QByteArray& dh, const QByteArray& sign) {
        QByteArray out;
        appendFramed(out, who.serverIdentityKey);
        appendFramed(out, who.userId.toUtf8());
        appendFramed(out, dh);
        appendFramed(out, sign);
        return out;
    };
    const QByteArray ours   = person(own, ownDhPublicKey, ownSignPublicKey);
    const QByteArray theirs = person(peer, peerDhPublicKey, peerSignPublicKey);

    // Ordered rather than concatenated in call order, since both sides pass their
    // own keys first and would otherwise compute different numbers.
    QByteArray combined = QByteArrayLiteral("SynapSYS-dm-safety-number-v1");
    combined += (ours < theirs) ? (ours + theirs) : (theirs + ours);

    return identityFingerprint(combined);
}

QSet<QString> DmPeerIdentityStore::verifiedPeers(const QString& ownAccountId, const QByteArray& masterKey) {
    QSet<QString> out;

    const QJsonObject peers = readPeers(pathFor(ownAccountId), masterKey);
    for (auto it = peers.constBegin(); it != peers.constEnd(); ++it) {
        const QJsonObject entry = it.value().toObject();

        // As load() reads it: pinned keys, and confirmed.
        if (b64(entry, "dhPublicKey").isEmpty() || b64(entry, "signPublicKey").isEmpty()) continue;
        if (entry["verified"].toBool(false)) out.insert(it.key());
    }
    return out;
}

bool DmPeerIdentityStore::takeDamaged() {
    return g_peersDamaged.exchange(false);
}

QJsonObject DmPeerIdentityStore::deviceListEntry(const QString& ownAccountId, const QString& userId,
                                                 const QByteArray& masterKey) {
    const QJsonObject peers = readPeers(pathFor(ownAccountId), masterKey);
    return peers.value(userId).toObject().value("devices").toObject();
}

void DmPeerIdentityStore::setDeviceListEntry(const QString& ownAccountId, const QString& userId,
                                             const QByteArray& masterKey, const QJsonObject& devices) {
    if (!LocalVault::isPeerId(userId)) return;

    const QString path = pathFor(ownAccountId);
    if (path.isEmpty()) return;

    // Read, changed and written under the file's lock, so two lists kept at
    // once do not lose one another.
    const QMutexLocker locked(&LocalVault::fileLock(path));
    QJsonObject peers = readPeers(path, masterKey);

    QJsonObject entry = peers.value(userId).toObject();
    if (devices.isEmpty()) {
        if (!entry.contains("devices")) return;
        entry.remove("devices");
    } else {
        entry["devices"] = devices;
    }

    if (entry.isEmpty()) peers.remove(userId);
    else peers[userId] = entry;
    writePeers(path, masterKey, peers);
}

QString DmPeerIdentityStore::pathFor(const QString& ownAccountId) {
    return LocalVault::accountFile(QStringLiteral("dm_peers_"), ownAccountId);
}

} // namespace synapsys::network
