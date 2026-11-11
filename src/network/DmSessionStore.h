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
#include <QObject>
#include <QString>

#include <functional>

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

            /**
             * @brief Whether what this side sends is written to disk.
             *
             * History is kept, or not, per direction, and each direction
             * switches at a marker inside its own stream of messages: the
             * sender flips its flag as it sends the marker, the receiver as
             * it reads it. Both ends therefore agree, message by message, on
             * what was kept, even with messages crossing in flight.
             */
            bool keepOutgoing = true;
            bool keepIncoming = true;  ///< Whether what the peer sends is written to disk.

            /**
             * @brief The mode this side has asked for or agreed to, while the switch is under way.
             *
             * "on", "off", or empty when nothing is being changed. A marker
             * from the peer is honoured only for the mode agreed here.
             */
            QString agreedMode;

            /** @return Whether any of the conversation is being kept off disk. */
            bool ephemeral() const { return !keepOutgoing || !keepIncoming; }
        };

        /**
         * @brief Whether a usable session with this peer is stored.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @return true if a session file exists.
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
         * On disk when it returns; a message received may use storeLater().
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
         * @brief Seals and writes a whole session, its history flags included.
         *
         * The same rule as the other overload: after every message.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param session The session to write.
         */
        static void store(const QString& ownAccountId, const QString& peerUserId,
                           const QByteArray& masterKey, const Session& session);

        /**
         * @brief Records a session that came of a message received, written a moment later.
         *
         * Kept in memory at once, where load() finds it, and written on a
         * thread of its own after a short wait, so a backlog of messages is a
         * write, not one each. Not for what is sent: a chain step taken for a
         * message that goes out must be on disk before it does, which store()
         * does. A conversation not open here is written now.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param session The session to keep.
         */
        static void storeLater(const QString& ownAccountId, const QString& peerUserId,
                                const QByteArray& masterKey, const Session& session);

        /** @brief Hands everything changed to the writer thread now, without waiting for it. */
        static void flush();

        /**
         * @brief Calls @p done, from the event loop of @p context, once everything changed so far is on disk.
         * @param context Whose thread @p done runs on; not called if it is gone.
         * @param done Told whether every write since the last such call worked.
         */
        static void whenDurable(QObject* context, std::function<void(bool ok)> done);

        /**
         * @brief Seals what is open under @p newKey from now on, where it was opened with @p oldKey.
         *
         * For a rotation (LocalVault::beginRotation): the open sessions
         * stay open, and what waits to be written is written under the new
         * key.
         */
        static void replaceKey(const QByteArray& oldKey, const QByteArray& newKey);

        /**
         * @brief Writes everything out, then drops the open sessions and their key from memory.
         *
         * Call on logout, and before anything removes the account's files.
         */
        static void closeAll();

        /**
         * @brief Deletes the stored session, ending the conversation's ability to decrypt.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Format of the stored file.
         *
         * Kept outside the sealed payload so it can be read without the master key.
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
