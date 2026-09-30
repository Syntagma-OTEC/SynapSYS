#include "DmSessionStore.h"

#include "LocalVault.h"

#include <QDir>
#include <sodium.h>

#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <stdexcept>

namespace synapsys::network {

bool DmSessionStore::exists(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (!QFile::exists(path)) return false;

    if (LocalVault::readJson(path)["v"].toInt(1) == kFormatVersion) return true;

    qInfo() << "Discarding a pre-ratchet DM session file; the conversation will renegotiate:" << path;
    QFile::remove(path);
    return false;
}

DmSessionStore::Session DmSessionStore::load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey) {
    if (!QFile::exists(pathFor(ownAccountId, peerUserId)))
        throw std::runtime_error("No DM session found for this peer");

    const QJsonObject obj = LocalVault::readJson(pathFor(ownAccountId, peerUserId));

    QByteArray plain = LocalVault::open(masterKey, obj);
    QJsonObject plainObj = QJsonDocument::fromJson(plain).object();
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    Session s;
    s.ratchet = crypto::DmRatchet::fromJson(plainObj["ratchet"].toObject());
    // One flag for the whole conversation, before history could change mid-way.
    const bool keep = !plainObj["ephemeral"].toBool(false);
    s.keepOutgoing = plainObj["keepOut"].toBool(keep);
    s.keepIncoming = plainObj["keepIn"].toBool(keep);
    s.agreedMode   = plainObj["agreed"].toString();

    if (!s.ratchet.isValid())
        throw std::runtime_error("DM session file holds no usable ratchet state");

    return s;
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId,
                   const QByteArray& masterKey,
                   const crypto::DmRatchet::State& ratchet, bool ephemeral)
{
    Session s;
    s.ratchet = ratchet;
    s.keepOutgoing = s.keepIncoming = !ephemeral;
    store(ownAccountId, peerUserId, masterKey, s);
}

void DmSessionStore::store(const QString& ownAccountId, const QString& peerUserId,
                   const QByteArray& masterKey, const Session& session)
{
    QJsonObject plainObj;
    plainObj["ratchet"]   = crypto::DmRatchet::toJson(session.ratchet);
    plainObj["ephemeral"] = session.ephemeral();
    plainObj["keepOut"]   = session.keepOutgoing;
    plainObj["keepIn"]    = session.keepIncoming;
    if (!session.agreedMode.isEmpty()) plainObj["agreed"] = session.agreedMode;
    QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

    QJsonObject obj = LocalVault::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

    obj["v"] = kFormatVersion;

    LocalVault::writeJsonAtomically(pathFor(ownAccountId, peerUserId), obj);
}

void DmSessionStore::remove(const QString& ownAccountId, const QString& peerUserId) {
    QFile::remove(pathFor(ownAccountId, peerUserId));
}

// --- Paths ---

QStringList DmSessionStore::peers(const QString& ownAccountId) {
    const QString prefix = QStringLiteral("dm_session_") + ownAccountId + QLatin1Char('_');
    QStringList out;
    const QDir dir(LocalVault::dataDir());
    for (const QString& name : dir.entryList({ prefix + QStringLiteral("*.json") }, QDir::Files)) {
        const QString peer = name.mid(prefix.size(), name.size() - prefix.size() - 5);
        if (!peer.isEmpty() && exists(ownAccountId, peer)) out << peer;
    }
    return out;
}

QString DmSessionStore::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    return LocalVault::dataDir() + "/dm_session_" + ownAccountId + "_" + peerUserId + ".json";
}

} // namespace synapsys::network
