#include "DmConversationState.h"

#include "src/vault/AccountFiles.h"
#include "src/vault/SealedFiles.h"

#include <sodium.h>

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include <exception>
#include <stdexcept>

namespace synapsys::network {

namespace {
    /** @brief The flags out of an unsealed payload (this file's, or a pre-54 session's). */
    DmConversationState::State fromPlain(const QJsonObject& obj) {
        DmConversationState::State s;
        s.keepOutgoing = obj.value("keepOut").toBool(true);
        s.keepIncoming = obj.value("keepIn").toBool(true);

        // Only the two modes a marker can name.
        const QString agreed = obj.value("agreed").toString();
        if (agreed == QLatin1String("on") || agreed == QLatin1String("off")) s.agreedMode = agreed;
        return s;
    }

    QJsonObject unseal(const QJsonObject& envelope, const QByteArray& masterKey) {
        QByteArray plain = SealedFiles::open(masterKey, envelope);
        const QJsonObject obj = QJsonDocument::fromJson(plain).object();
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        return obj;
    }
}

bool DmConversationState::exists(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pathFor(ownAccountId, peerUserId);
    return !path.isEmpty() && QFile::exists(path);
}

QStringList DmConversationState::peers(const QString& ownAccountId) {
    QStringList out;
    if (!AccountFiles::isAccountId(ownAccountId)) return out;

    const QString prefix = QStringLiteral("dm_conv_") + ownAccountId + QLatin1Char('_');
    const QDir dir(AccountFiles::dataDir());
    for (const QString& name : dir.entryList({ prefix + QStringLiteral("*.json") }, QDir::Files, QDir::Name)) {
        const QString peer = name.mid(prefix.size(), name.size() - prefix.size() - 5);
        if (AccountFiles::isPeerId(peer)) out << peer;
    }
    return out;
}

DmConversationState::State DmConversationState::load(const QString& ownAccountId, const QString& peerUserId,
                                                     const QByteArray& masterKey) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty() || !QFile::exists(path)) return State{};

    const QJsonObject envelope = SealedFiles::readJson(path);
    if (envelope.isEmpty()) throw std::runtime_error("DM conversation file is damaged");
    return fromPlain(unseal(envelope, masterKey));
}

void DmConversationState::store(const QString& ownAccountId, const QString& peerUserId,
                                const QByteArray& masterKey, const State& state) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (path.isEmpty()) throw std::runtime_error("DM conversation named by a malformed id");

    QJsonObject plainObj;
    plainObj["keepOut"] = state.keepOutgoing;
    plainObj["keepIn"] = state.keepIncoming;
    if (!state.agreedMode.isEmpty()) plainObj["agreed"] = state.agreedMode;
    QByteArray plain = QJsonDocument(plainObj).toJson(QJsonDocument::Compact);

    QJsonObject obj = SealedFiles::seal(masterKey, plain);
    sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
    obj["v"] = kFormatVersion;

    SealedFiles::writeJsonAtomically(path, obj);
}

void DmConversationState::remove(const QString& ownAccountId, const QString& peerUserId) {
    const QString path = pathFor(ownAccountId, peerUserId);
    if (!path.isEmpty()) SealedFiles::removeFile(path);
}

int DmConversationState::adoptLegacySessions(const QString& ownAccountId, const QByteArray& masterKey) {
    if (!AccountFiles::isAccountId(ownAccountId)) return 0;

    // dm_session_<account>_<peer>.json, the peer a bare user id: a session of
    // protocol 54 has a device id after it and never matches.
    static const QRegularExpression legacy(QStringLiteral("\\Adm_session_[0-9A-F]{32}_([0-9]{1,20})\\.json\\z"));
    const QString prefix = QStringLiteral("dm_session_") + ownAccountId + QLatin1Char('_');
    const QDir dir(AccountFiles::dataDir());

    int dropped = 0;
    for (const QString& name : dir.entryList({ prefix + QStringLiteral("*.json") }, QDir::Files)) {
        const QRegularExpressionMatch m = legacy.match(name);
        if (!m.hasMatch() || !name.startsWith(prefix)) continue;

        const QString peer = m.captured(1);
        const QString path = dir.absoluteFilePath(name);

        // What it agreed survives it, unless something newer is there already.
        if (!masterKey.isEmpty() && !exists(ownAccountId, peer)) {
            try {
                const QJsonObject envelope = SealedFiles::readJson(path);
                if (!envelope.isEmpty()) store(ownAccountId, peer, masterKey, fromPlain(unseal(envelope, masterKey)));
            } catch (const std::exception& e) {
                qWarning() << "DM: an old session's history agreement could not be kept:" << e.what();
            }
        }

        if (SealedFiles::removeFile(path)) ++dropped;
    }
    return dropped;
}

QString DmConversationState::pathFor(const QString& ownAccountId, const QString& peerUserId) {
    return AccountFiles::accountFile(QStringLiteral("dm_conv_"), ownAccountId, peerUserId);
}

} // namespace synapsys::network
