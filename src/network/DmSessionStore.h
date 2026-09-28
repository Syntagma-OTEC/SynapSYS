/**
 * @file DmSessionStore.h
 * @brief On-disk store for one conversation's ratchet state per peer.
 * @author SashexSRB
 *
 * The file is sealed at rest under the account's master key, so the on-disk
 * copy is useless without it. See LocalVault.h.
 */

#pragma once

#include <QStringList>

#include "src/utils/DmRatchet.h"

#include <QByteArray>
#include <QString>

namespace synapsys::network {

    /**
     * @class DmSessionStore
     * @brief Seals, reopens and deletes the ratchet state of one conversation.
     */
    class DmSessionStore {
    public:
        /**
         * @struct Session
         * @brief Everything kept about one conversation between messages.
         */
        struct Session {
            crypto::DmRatchet::State ratchet; ///< The ratchet, mid-conversation.
            bool ephemeral = false;           ///< True if history is not written to disk.
        };

        /**
         * @brief Whether a usable session with this peer is stored.
         *
         * A file in the pre-ratchet format is deleted here rather than reported.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @return true if a session in the current format exists.
         */
        static bool exists(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Everyone the local account has a stored session with.
         * @param ownAccountId The local account.
         * @return Their user ids.
         */
        static QStringList peers(const QString& ownAccountId);

        /**
         * @brief Unseals the stored session.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @return The ratchet state and the conversation's ephemeral flag.
         * @throws std::runtime_error if absent, if @p masterKey is wrong, or if the file is corrupt.
         */
        static Session load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey);

        /**
         * @brief Seals and writes the ratchet state, replacing any previous one.
         *
         * Must be called after every message in either direction: a chain step
         * taken in memory and not written back is taken again, reusing a key.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param ratchet The state to write.
         * @param ephemeral Whether history is kept off disk for this conversation.
         */
        static void store(const QString& ownAccountId, const QString& peerUserId,
                           const QByteArray& masterKey,
                           const crypto::DmRatchet::State& ratchet, bool ephemeral);

        /**
         * @brief Deletes the stored session, ending the conversation's ability to decrypt.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Format of the stored file.
         *
         * Version 1 cannot be upgraded in place, so exists() deletes it and the
         * conversation renegotiates. Kept outside the sealed payload so exists()
         * can read it without the master key.
         */
        static constexpr int kFormatVersion = 2;

    private:
        /**
         * @brief Where this conversation's session file lives.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @return Absolute path to the sealed file.
         */
        static QString pathFor(const QString& ownAccountId, const QString& peerUserId);
    };

}
