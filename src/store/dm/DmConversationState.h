/**
 * @file DmConversationState.h
 * @brief What is agreed per conversation, apart from the ratchets of its device sessions (17d).
 * @author SashexSRB
 *
 * Since protocol 54 a conversation with a person is a set of device sessions,
 * each with a ratchet of its own (DmSessionStore). Whether history is kept
 * is still agreed once per conversation, so it lives here, in
 * dm_conv_<account>_<peer>.json, sealed under the master key like every
 * store (LocalVault.h). Unlike the sessions, this file goes to a device that
 * links (LinkTransfer): agreements are the person's, not the device's.
 *
 * Small and rarely written (at a history marker): read and written straight
 * through, no cache.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace synapsys::network {

    /**
     * @class DmConversationState
     * @brief Seals, reopens and deletes a conversation's history agreement.
     */
    class DmConversationState {
    public:
        /**
         * @struct State
         * @brief The history agreement of one conversation.
         */
        struct State {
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

            /** @return A state with both directions kept, or neither. */
            static State withHistory(bool keep) {
                State s;
                s.keepOutgoing = s.keepIncoming = keep;
                return s;
            }
        };

        /** @return Whether an agreement is stored for this conversation. */
        static bool exists(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Everyone the local account has a stored agreement with.
         * @return Their user ids.
         */
        static QStringList peers(const QString& ownAccountId);

        /**
         * @brief The stored agreement.
         * @return It; the default (history kept both ways) when none is stored.
         * @throws std::runtime_error if the file is there and @p masterKey does not open it, or it is corrupt.
         */
        static State load(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey);

        /**
         * @brief Seals and writes the agreement, replacing any previous one. On disk when it returns.
         * @throws std::runtime_error when an id is malformed or the file cannot be written.
         */
        static void store(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                          const State& state);

        /** @brief Deletes the agreement (the conversation ended). */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Drops the session files from before protocol 54, keeping what they had agreed.
         *
         * dm_session_<account>_<peer>.json held one ratchet per person and the
         * history flags with it; the ratchet cannot work with protocol 54
         * (new prekeys, DM-v4). For each such file: if it opens under
         * @p masterKey and no agreement is stored for that peer yet, its
         * flags become the conversation's agreement; then the file is
         * deleted, opened or not. Call once after the vault opens, before
         * any DM work.
         *
         * @param ownAccountId The local account.
         * @param masterKey The master key; empty only deletes.
         * @return How many old files were deleted.
         */
        static int adoptLegacySessions(const QString& ownAccountId, const QByteArray& masterKey);

        /** @brief Format of the stored file, kept outside the sealed payload. */
        static constexpr int kFormatVersion = 1;

    private:
        static QString pathFor(const QString& ownAccountId, const QString& peerUserId);
    };

}
