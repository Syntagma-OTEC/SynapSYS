/**
 * @file ServerTrustStore.h
 * @brief Trust-on-first-use store for server identity keys.
 * @author SashexSRB
 *
 * One pinned key per saved server entry. A server that presents a different
 * key than the pinned one is refused rather than trusted, which is what makes
 * the handshake worth anything against an operator or network attacker.
 */

#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

namespace synapsys::network {

    /**
     * @class ServerTrustStore
     * @brief Reads and writes the pinned identity key of every saved server.
     */
    class ServerTrustStore {
    public:
        /**
         * @brief Loads the store, creating nothing until something is pinned.
         * @param filePath Overridable for tests; defaults to known_servers.json in AppData.
         */
        explicit ServerTrustStore(const QString& filePath = defaultPath());

        /**
         * @brief Whether an identity key is already pinned for a server.
         * @param serverId The saved-server entry's identifier.
         * @return true if a key is held.
         */
        bool hasPinnedKey(const QString& serverId) const;

        /**
         * @brief The pinned identity key for a server.
         * @param serverId The saved-server entry's identifier.
         * @return The key, or an empty array if none is pinned.
         */
        QByteArray pinnedKey(const QString& serverId) const;

        /**
         * @brief Pins or re-pins the identity key for a server.
         *
         * Call only after the user has confirmed the fingerprint.
         *
         * @param serverId The saved-server entry's identifier.
         * @param identityPubKey The key to pin.
         */
        void trust(const QString& serverId, const QByteArray& identityPubKey);

        /**
         * @brief Drops the pinned key for a server.
         * @param serverId The saved-server entry's identifier.
         */
        void forget(const QString& serverId);

        /**
         * @brief Formats a key for a trust prompt.
         * @param identityPubKey The key to fingerprint.
         * @return A string like "a1b2:c3d4:...".
         */
        static QString fingerprint(const QByteArray& identityPubKey);

    private:
        /** @brief File the pinned keys are read from and written to. */
        QString path;

        /** @brief Pinned key per server id. */
        QMap<QString, QByteArray> entries;

        /**
         * @brief The store's location when the caller does not name one.
         * @return Path to known_servers.json in the local app data directory.
         */
        static QString defaultPath();

        /** @brief Reads the file into @ref entries, leaving it empty if absent. */
        void load();

        /** @brief Writes @ref entries back to the file. */
        void save() const;
    };

}
