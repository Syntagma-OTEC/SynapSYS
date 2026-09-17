/**
* @file DmSessionStore.h
 * @brief On-disk store for one agreed DM session key per peer.
 * @author SashexSRB
 *
 * The file is sealed at rest: Argon2id stretches the account password into a
 * secretbox key, so the on-disk copy is useless without it.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::network {

    class DmSessionStore {
    public:
        struct Session {
            QByteArray sessionKey;
            bool ephemeral = false;
        };

        /** @brief True if a session with @p peerUserId has already been agreed and stored. */
        static bool exists(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Unseals the stored session for @p peerUserId.
         * @throws std::runtime_error if absent, if @p password is wrong, or if the file is corrupt.
         */
        static Session load(const QString& ownAccountId, const QString& peerUserId, const QString& password);

        /** @brief Seals and writes the session key, replacing any previous one. */
        static void store(const QString& ownAccountId, const QString& peerUserId,
                           const QString& password, const QByteArray& sessionKey, bool ephemeral);

        /** @brief Deletes the stored session. Ends the conversation's ability to decrypt. */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

    private:
        static QString pathFor(const QString& ownAccountId, const QString& peerUserId);
        static QByteArray deriveKey(const QString& password, const QByteArray& salt);
    };

}
