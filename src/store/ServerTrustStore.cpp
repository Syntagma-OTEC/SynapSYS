#include "ServerTrustStore.h"

#include "src/shared/IdentityFingerprint.h"
#include "src/platform/AppPaths.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

using synapsys::utils::appDataDir;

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

    // --- Persistence ---

    QString ServerTrustStore::defaultPath() {
        return appDataDir() + "/known_servers.json";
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

        // Whole or not at all: a write cut short (a crash, a full disk) must
        // not leave every pin unreadable, which would turn the next connect to
        // each server into a first one, trusted on the user's word again.
        QSaveFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return;
        f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        if (!f.commit()) return;

        // Anyone who can rewrite this file can re-pin a server to their own
        // key, so it is nobody else's to write.
        synapsys::utils::makePrivateFile(path);
    }

} // namespace synapsys::network
