/**
 * @file DmHistoryStore.h
 * @brief On-disk plaintext history for one DM conversation.
 * @author SashexSRB
 *
 * The file is sealed at rest: Argon2id stretches the account password into a
 * secretbox key, so the on-disk copy is useless without it.
 *
 * Ephemeral conversations never reach this class at all - DmMessageController
 * simply doesn't call appendMessage for them, and keeps the messages in
 * ClientSession's in-memory cache instead.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace synapsys::network {

    class DmHistoryStore {
    public:
        struct MessageRecord {
            QString fromUserId;
            QString toUserId;
            QString plaintext;
            qint64  timestampMs = 0;
            bool edited = false;
        };

        /**
         * @brief Loads and unseals the whole conversation. Empty if no file exists.
         * @throws std::runtime_error if the file exists but @p password is wrong.
         */
        static QVector<MessageRecord> load(const QString& ownAccountId, const QString& peerUserId,
                                            const QString& password);

        // Caller decides whether to call this at all — for ephemeral sessions,
        // AppController simply never calls appendMessage in the first place.
        static void appendMessage(const QString& ownAccountId, const QString& peerUserId,
                                   const QString& password, const MessageRecord& msg);

        /** @brief Deletes the conversation's history file outright. */
        static void remove(const QString& ownAccountId, const QString& peerUserId);

        /** @brief Rewrites the record with matching @p timestampMs. @return false if not found. */
        static bool editMessage(const QString& ownAccountId, const QString& peerUserId,
                                 const QString& password, qint64 timestampMs, const QString& newPlaintext);

        /** @brief Drops the record with matching @p timestampMs. @return false if not found. */
        static bool deleteMessageRecord(const QString& ownAccountId, const QString& peerUserId,
                                         const QString& password, qint64 timestampMs);

    private:
        /** @brief Re-seals and rewrites the entire conversation. */
        static void save(const QString& ownAccountId, const QString& peerUserId,
                          const QString& password, const QVector<MessageRecord>& messages);

        static QString pathFor(const QString& ownAccountId, const QString& peerUserId);
        static QByteArray deriveKey(const QString& password, const QByteArray& salt);
    };

}
