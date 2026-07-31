/**
 * @file ServerTrustStore.h
 * @brief TOFU-style trust store for server identity keys, one per saved server entry.
 * @author SashexSRB
 */

#pragma once

#include "src/network/IdentityFingerprint.h"

#include <sodium.h>
#include <QByteArray>
#include <QString>
#include <QMap>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QStandardPaths>
#include <QDir>

namespace synapsys::network {

    class ServerTrustStore {
    public:
        explicit ServerTrustStore(const QString& filePath = defaultPath()) : path(filePath) {
            load();
        }

        bool hasPinnedKey(const QString& serverId) const {
            return entries.contains(serverId);
        }

        QByteArray pinnedKey(const QString& serverId) const {
            return entries.value(serverId);
        }

        /** Pins or re-pins the identity key for a server. Call only after explicit user confirmation. */
        void trust(const QString& serverId, const QByteArray& identityPubKey) {
            entries[serverId] = identityPubKey;
            save();
        }

        void forget(const QString& serverId) {
            entries.remove(serverId);
            save();
        }

        /** Human-readable fingerprint for a trust prompt, e.g. "a1b2:c3d4:...". */
        static QString fingerprint(const QByteArray& identityPubKey) {
            return identityFingerprint(identityPubKey);
        }

    private:
        QString path;
        QMap<QString, QByteArray> entries;

        static QString defaultPath() {
            QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
            QDir().mkpath(dir);
            return dir + "/known_servers.json";
        }

        void load() {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) return;
            QJsonObject obj = QJsonDocument::fromJson(f.readAll()).object();
            for (auto it = obj.begin(); it != obj.end(); ++it)
                entries[it.key()] = QByteArray::fromBase64(it.value().toString().toLatin1());
        }

        void save() const {
            QJsonObject obj;
            for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
                obj[it.key()] = QString::fromLatin1(it.value().toBase64());
            QFile f(path);
            if (f.open(QIODevice::WriteOnly))
                f.write(QJsonDocument(obj).toJson(QJsonDocument::Compact));
        }
    };
}