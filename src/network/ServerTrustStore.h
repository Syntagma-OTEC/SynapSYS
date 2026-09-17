/**
* @file ServerTrustStore.h
 * @brief TOFU-style trust store for server identity keys, one per saved server entry.
 * @author SashexSRB
 */

#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

namespace synapsys::network {

    class ServerTrustStore {
    public:
        /** @param filePath Overridable for tests; defaults to known_servers.json in AppData. */
        explicit ServerTrustStore(const QString& filePath = defaultPath());

        bool hasPinnedKey(const QString& serverId) const;
        QByteArray pinnedKey(const QString& serverId) const;

        /** Pins or re-pins the identity key for a server. Call only after explicit user confirmation. */
        void trust(const QString& serverId, const QByteArray& identityPubKey);

        void forget(const QString& serverId);

        /** Human-readable fingerprint for a trust prompt, e.g. "a1b2:c3d4:...". */
        static QString fingerprint(const QByteArray& identityPubKey);

    private:
        QString path;
        QMap<QString, QByteArray> entries;

        static QString defaultPath();
        void load();
        void save() const;
    };

}
