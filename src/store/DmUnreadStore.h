/**
 * @file DmUnreadStore.h
 * @brief How many messages each DM conversation has waiting, kept across restarts.
 * @author SashexSRB
 *
 * Sealed under the account's master key like the DM history it counts: who
 * wrote to you and how much is as private as what they wrote.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

namespace synapsys::network {

    /**
     * @class DmUnreadStore
     * @brief Unread count per peer, for one account.
     */
    class DmUnreadStore {
    public:
        /** @brief The last message read in a conversation: its sender's timestamp and its id. */
        struct Position {
            qint64 ts = 0;
            QString id;
        };

        /** @brief What the file keeps besides the counts: read positions, and when the unread ones were sent. */
        struct Extra {
            QHash<QString, Position> positions;
            QHash<QString, QList<qint64>> unreadTs;   ///< Oldest first, the newest kMaxUnreadTs at most.
        };

        /** @brief Most unread timestamps kept per conversation. */
        static constexpr int kMaxUnreadTs = 256;

        /**
         * @brief Whether a message may be a read position of @p peerUserId's conversation.
         *
         * Only one the peer sent: an own message carries this device's own
         * clock, which may run ahead of the peer's, and a position stamped by
         * it would clear on every other device messages sent after it.
         */
        static bool isPositionCandidate(const QString& peerUserId, const QString& senderUserId, const QString& messageId) {
            return !peerUserId.isEmpty() && senderUserId == peerUserId && !messageId.isEmpty()
                   && !messageId.startsWith(QStringLiteral("divider-"));
        }

        /**
         * @brief Another device read @p peerUserId's conversation up to a message sent at @p positionTs.
         *
         * The unread ones sent no later are read; their timestamps go from
         * @p extra. Unread ones without a known time (from before times were
         * kept) are older than every known one: read when the oldest known
         * one is, or, with none known, when @p latestTs (the newest message
         * that came this session, 0 if none) is.
         *
         * @return How many stay unread (never more than @p count).
         */
        static int readUpTo(Extra& extra, const QString& peerUserId, int count, qint64 positionTs, qint64 latestTs);

        /** @return The positions and timestamps saved with the counts; empty when none. */
        static Extra loadExtra(const QString& ownAccountId, const QByteArray& masterKey);

        /**
         * @brief Reads the saved counts.
         * @param ownAccountId The local account.
         * @param masterKey Its master key.
         * @return Count per peer user id; empty if nothing is saved or it will not open.
         */
        static QHash<QString, int> load(const QString& ownAccountId, const QByteArray& masterKey);

        /**
         * @brief Replaces the saved counts.
         * @param ownAccountId The local account.
         * @param masterKey Its master key.
         * @param counts Count per peer user id; zero entries are dropped.
         */
        static void save(const QString& ownAccountId, const QByteArray& masterKey, const QHash<QString, int>& counts,
                         const Extra& extra = {});

    private:
        /**
         * @brief Where an account's counts live.
         * @param ownAccountId The local account.
         * @return The file path.
         */
        static QString pathFor(const QString& ownAccountId);
    };

}
