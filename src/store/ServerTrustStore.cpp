#include "ServerTrustStore.h"

#include "src/shared/IdentityFingerprint.h"
#include "src/platform/AppPaths.h"
#include "src/platform/DevicePrivateFile.h"

#include <QJsonObject>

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
        const QJsonDocument file = synapsys::utils::DevicePrivateFile::read(path);
        const QJsonObject obj = file.object();
        for (auto it = obj.begin(); it != obj.end(); ++it) {
            if (it.value().isString()) entries[it.key()] = QByteArray::fromBase64(it.value().toString().toLatin1());
            else synapsys::utils::DevicePrivateFile::hold(path);
        }
        if (!file.isNull() && !file.isObject()) synapsys::utils::DevicePrivateFile::hold(path);
    }

    void ServerTrustStore::save() const {
        QJsonObject obj;
        for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
            obj[it.key()] = QString::fromLatin1(it.value().toBase64());

        // Whole (a cut write would make every next connect a first one) and the owner's alone (else anyone could re-pin).
        synapsys::utils::DevicePrivateFile::write(path, QJsonDocument(obj));
    }

} // namespace synapsys::network
