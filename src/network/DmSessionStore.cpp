#include "DmSessionStore.h"

#include "LocalVault.h"

#include <sodium.h>

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <stdexcept>

namespace synapsys::network {

bool DmSessionStore::exists(const QString& ownAccountId, const QString& peerUserId) {
    return QFile::exists(pathFor(ownAccountId, peerUserId));
}

DmSessionStore::Session DmSessionStore::load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey) {
    if (!QFile::exists(pathFor(ownAccountId, peerUserId)))
        throw std::runtime_error("No DM session found for this peer");

    const QJsonObject obj = LocalVault::readJson(pathFor(ownAccountId, peerUserId));

    QByteArray plain = LocalVault::open(masterKey, obj);
    QJsonObject plainObj = QJsonDocument::fromJson(plain).object();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    Session s;
    s.sessionKey = QByteArray::fromBase64(plainObj["sessionKey"].toString().toLatin1());
    s.ephemeral  = plainObj["ephemeral"].toBool(false);
    return s;
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId,
                   const QByteArray& masterKey, const QByteArray& sessionKey, bool ephemeral)
{
    QJsonObject plainObj;
    plainObj["sessionKey"] = QString::fromLatin1(sessionKey.toBase64());
    plainObj["ephemeral"]  = ephemeral;
    QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

    const QJsonObject obj = LocalVault::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    LocalVault::writeJsonAtomically(pathFor(ownAccountId, peerUserId), obj);
}

void DmSessionStore::remove(const QString& ownAccountId, const QString& peerUserId) {
    QFile::remove(pathFor(ownAccountId, peerUserId));
}

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------

QString DmSessionStore::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    return LocalVault::dataDir() + "/dm_session_" + ownAccountId + "_" + peerUserId + ".json";
}

} // namespace synapsys::network
