#include "ServerTrustStore.h"

#include "src/network/IdentityFingerprint.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace synapsys::network {

    ServerTrustStore::ServerTrustStore(const QString& filePath) : path(filePath) {
        load();
    }

    bool ServerTrustStore::hasPinnedKey(const QString& serverId) const {
        return entries.contains(serverId);
    }

    QByteArray ServerTrustStore::pinnedKey(const QString& serverId) const {
        return entries.value(serverId);
    }

    void ServerTrustStore::trust(const QString& serverId, const QByteArray& identityPubKey) {
        entries[serverId] = identityPubKey;
        save();
    }

    void ServerTrustStore::forget(const QString& serverId) {
        entries.remove(serverId);
        save();
    }

    QString ServerTrustStore::fingerprint(const QByteArray& identityPubKey) {
        return identityFingerprint(identityPubKey);
    }

    // ---------------------------------------------------------------------------
    // Persistence
    // ---------------------------------------------------------------------------

    QString ServerTrustStore::defaultPath() {
        QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
        return dir + "/known_servers.json";
    }

    void ServerTrustStore::load() {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return;
        QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
        for (auto it = obj.begin(); it != obj.end(); ++it)
            entries[it.key()] = QByteArray::fromBase64(it.value().toString().toLatin1());
    }

    void ServerTrustStore::save() const {
        QJsonObject obj;
        for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
            obj[it.key()] = QString::fromLatin1(it.value().toBase64());
        QFile f(path);
        if (f.open(QIODevice::WriteOnly))
            f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
    }

} // namespace synapsys::network
