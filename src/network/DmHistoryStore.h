/**
 * @file DmHistoryStore.h
 * @brief On-disk plaintext history for one DM conversation.
 * @author SashexSRB
 *
 * The file is sealed at rest under the account's master key, so the on-disk
 * copy is useless without it. See LocalVault.h.
 *
 * Ephemeral messages never reach this class at all: DmMessageController
 * simply does not call appendMessage for them, and keeps them in
 * ClientSession's in-memory cache instead. What does reach it, besides
 * messages, is the record of history being switched on or off and of the
 * conversation being saved elsewhere, so a gap left by an ephemeral stretch
 * still shows as one after a restart.
 */

#pragma once

#include "src/model/Message.h"

#include <QByteArray>
#include <QObject>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <QtGlobal>

#include <functional>

class QTimer;

namespace synapsys::network {

    /**
     * @class DmHistoryStore
     * @brief Reads and rewrites one conversation's sealed message history.
     */
    class DmHistoryStore {
    public:
        /**
         * @struct MessageRecord
         * @brief One direct message as it is kept on disk.
         */
        struct MessageRecord {
            QString fromUserId;   ///< Sender's user id.
            QString toUserId;     ///< Recipient's user id.
            QString plaintext;    ///< The message text, sealed with the rest of the file.
            qint64  timestampMs = 0; ///< Send time in milliseconds.
            bool edited = false;  ///< True once the sender has edited the message.

            /**
             * @brief Set for a record that is an event, not a message.
             *
             * "historyOff", "historyOn" or "exported", with fromUserId naming
             * who caused it and plaintext empty; or "pinned", with plaintext
             * the id of the message pinned.
             */
            QString event {};

            /**
             * @brief The message's id, chosen by its sender and sealed with it; see DmEnvelope.
             *
             * What edits and deletions name it by. Empty for an event.
             */
            QString id {};


            /**
             * @brief When this device wrote the record, in milliseconds; 0 if it was not noted.
             *
             * The file is kept in the order records reached this device, and
             * read back in it; this is for placing what was never written to
             * it among them, as messages of an ephemeral stretch are.
             * appendMessage() sets it.
             */
            qint64 arrivedAtMs = 0;

            /** @brief When the message was pinned, in milliseconds; 0 while it is not. */
            qint64 pinnedAtMs = 0;

            /** @brief Who pinned it; empty while it is not pinned. */
            QString pinnedBy {};

            /** @brief Who reacted to it with what, in the order each was first chosen. */
            QVector<synapsys::model::Reaction> reactions {};

            /**
             * @brief Where a personal note was saved from: server, place, author, time (PersonalNotes::cleanSource).
             *
             * Empty for anything else.
             */
            QJsonObject source {};
        };

        /**
         * @brief Whether any record, whoever wrote it, already goes by @p id.
         * @param records The conversation.
         * @param id The id to look for.
         */
        static bool hasId(const QVector<MessageRecord>& records, const QString& id) {
            for (const MessageRecord& r : records)
                if (r.event.isEmpty() && r.id == id) return true;
            return false;
        }

        /**
         * @brief Loads and unseals the whole conversation.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @return Every stored record, or an empty vector if no file exists.
         * @throws std::runtime_error if the file exists but @p masterKey is wrong.
         */
        static QVector<MessageRecord> load(const QString& ownAccountId, const QString& peerUserId,
                                            const QByteArray& masterKey);

        /**
         * @brief Reads a conversation's file as it is on disk, past the cache: safe on a worker thread.
         *
         * What is not written yet is not in it: call whenDurable() first. Throws when the file does not open.
         */
        static QVector<MessageRecord> loadFromDisk(const QString& ownAccountId, const QString& peerUserId,
                                                   const QByteArray& masterKey);

        /**
         * @brief Appends one message to the conversation.
         *
         * Only called for conversations meant to persist; an ephemeral one
         * never reaches this class.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param msg The record to append.
         */
        static void appendMessage(const QString& ownAccountId, const QString& peerUserId,
                                   const QByteArray& masterKey, const MessageRecord& msg);

        /**
         * @brief Deletes the conversation's history file outright.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

        /**
         * @brief Replaces a conversation's records whole, as one write: the old file stands until the new one is in.
         *
         * Reads it first, so a file that does not open throws here and stays as it was.
         *
         * @param records Already in order and within the store's bounds.
         */
        static void replaceAll(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                               const QVector<MessageRecord>& records);

        /**
         * @brief Whether a message of the conversation goes by @p id; hasId() without the copy.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param id The id to look for.
         * @return true if a message (not an event) has it.
         */
        static bool containsId(const QString& ownAccountId, const QString& peerUserId,
                               const QByteArray& masterKey, const QString& id);

        /**
         * @brief Starts reading a conversation on another thread, for load() to find it open.
         *
         * Reading, unsealing and parsing a long history is the slow part of
         * its first use; asked for at sign-in for the conversations there
         * are, it is done by the time one is touched. A conversation not
         * read ahead is read by load() as before.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         */
        static void prefetch(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey);

        /** @brief Waits until every change asked for is on disk. */
        static void flushWrites();

        /**
         * @brief Calls @p done, from the event loop of @p context, once every change so far is on disk.
         * @param context Whose thread @p done runs on; not called if it is gone.
         * @param done Told whether every write since the last such call worked.
         */
        static void whenDurable(QObject* context, std::function<void(bool ok)> done);

        /**
         * @brief Seals what is open under @p newKey from now on, where it was opened with @p oldKey.
         *
         * For a rotation (LocalVault::beginRotation): the open conversations
         * stay open, and what waits to be written is written under the new
         * key. Does the same for DmSessionStore's open sessions.
         */
        static void replaceKey(const QByteArray& oldKey, const QByteArray& newKey);

        /**
         * @brief Writes everything out, then drops the open conversations from memory.
         *
         * Call on logout, and before anything removes the account's files:
         * a write still waiting would otherwise bring one back. Closes
         * DmSessionStore's open sessions the same way.
         */
        static void closeAll();

        /** @brief Most records a conversation keeps; the oldest go first. */
        static constexpr int kMaxRecords = 50000;

        /** @brief Most characters of text a conversation keeps; the oldest go first. */
        static constexpr qint64 kMaxChars = 32LL * 1024 * 1024;

        /**
         * @brief Pins or unpins one stored message, whoever wrote it.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param id The message.
         * @param pinnedAtMs When it was pinned; 0 to unpin.
         * @param pinnedBy Who pinned it.
         * @return false if there is no such message, or it already was as asked.
         */
        /**
         * @brief Adds or takes back one person's reaction to a stored message, whoever wrote it.
         * @param maxKinds How many different reactions a message may have.
         * @param found Set to whether there is such a message.
         * @return Whether anything changed: false too for one kind too many.
         */
        static bool setReaction(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                                const QString& id, const QString& key, quint64 user, bool on, int maxKinds,
                                bool* found = nullptr);

        static bool setPinned(const QString& ownAccountId, const QString& peerUserId, const QByteArray& masterKey,
                              const QString& id, qint64 pinnedAtMs, const QString& pinnedBy);

        /**
         * @brief Rewrites the text of one stored message, its author's.
         *
         * Matched by author and id together: one side of a conversation
         * cannot reach a message of the other's, whatever id it names.
         *
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param authorUserId Who wrote the message.
         * @param id Its id.
         * @param newPlaintext The replacement text.
         * @return false if that author has no message with that id.
         */
        static bool editMessage(const QString& ownAccountId, const QString& peerUserId,
                                 const QByteArray& masterKey, const QString& authorUserId,
                                 const QString& id, const QString& newPlaintext);

        /**
         * @brief Drops one stored message, its author's.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @param masterKey The local account's master key.
         * @param authorUserId Who wrote the message.
         * @param id Its id.
         * @return false if that author has no message with that id.
         */
        static bool deleteMessageRecord(const QString& ownAccountId, const QString& peerUserId,
                                         const QByteArray& masterKey, const QString& authorUserId,
                                         const QString& id);

    private:
        /**
         * @brief Notes that an open conversation changed, to be written a moment later.
         *
         * The conversation stays open in memory for the session, so a message
         * that comes costs no read, and is changed in place. The whole file is
         * sealed and written on a thread of its own, once for a burst of changes
         * and only the newest state of it. The oldest records go past
         * kMaxRecords or kMaxChars.
         *
         * @param path The conversation's file.
         */
        static void markDirty(const QString& path);

        /** @brief Hands every changed conversation to the writer thread. */
        static void handOverDirty();

        /** @brief The timer that does it, a moment after the first change; GUI thread only. */
        static QTimer* writeTimer();

        /** @brief Has the newest state of a file written on the writer thread. */
        static void scheduleWrite(const QString& path, const QByteArray& masterKey,
                                  const QVector<MessageRecord>& records);

        /** @brief Reads and opens the file itself. */
        static QVector<MessageRecord> readFile(const QString& path, const QByteArray& masterKey);

        /** @brief Seals and writes the file itself; on the writer thread. */
        static void writeFile(const QString& path, const QByteArray& masterKey, const QVector<MessageRecord>& messages);

        /** @brief Remembers a conversation as open, dropping the least recently used past the limit. */
        static void keepOpen(const QString& path, const QByteArray& masterKey, const QVector<MessageRecord>& records);

        /**
         * @brief Where this conversation's history file lives.
         * @param ownAccountId The local account.
         * @param peerUserId The other participant.
         * @return Absolute path to the sealed file.
         */
        static QString pathFor(const QString& ownAccountId, const QString& peerUserId);
    };

}
