/**
 * @file SavedMessages.h
 * @brief The messages one account saved to read again, each with an optional reminder.
 * @author SashexSRB
 *
 * Kept on this device only and sealed under the account's master key, like
 * favourite GIFs: what someone saves is theirs to know. Each keeps a plain
 * copy of the words as they were, so a saved message from a direct message
 * can still be read after its history is gone, and where and by whom it was,
 * as it was then. A reminder that came due while the app was closed shows
 * once at the next start: reminded() marks that it did.
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

namespace synapsys::network {

    /**
     * @class SavedMessages
     * @brief The open account's saved messages, the last saved first.
     */
    class SavedMessages : public QObject {
        Q_OBJECT

    public:
        /** @brief Most messages kept; one more is refused. */
        static constexpr int kMaxEntries = 500;

        /** @brief Most characters of a message's words kept. */
        static constexpr int kMaxText = 4000;

        /** @brief Most characters of a name or a place kept. */
        static constexpr int kMaxName = 200;

        /**
         * @struct Entry
         * @brief One saved message. Every text is anyone's: shown as it is, never as markup.
         */
        struct Entry {
            bool    dm = false;       ///< From a direct message.
            QString placeId;          ///< The channel or thread; for a DM, the other person's user id.
            QString messageId;        ///< The message.
            QString authorId;         ///< Who wrote it.
            QString author;           ///< Their name, as it was.
            QString where;            ///< "#channel", "#channel › thread", or the other person's name.
            QString text;             ///< The words, plain.
            qint64  sentMs = 0;       ///< When it was sent.
            qint64  savedMs = 0;      ///< When it was saved.
            qint64  remindMs = 0;     ///< When to remind; 0 for never.
            bool    reminded = false; ///< Whether the reminder has been shown.

            /** @return Its key: where and which, unique among the entries. */
            QString key() const { return (dm ? QStringLiteral("d:") : QStringLiteral("c:")) + placeId + QLatin1Char(':') + messageId; }
        };

        /** @return The one list, for the account that is open. */
        static SavedMessages& instance();

        /**
         * @brief Opens an account's list, once its master key is known.
         * @param accountId The account.
         * @param masterKey Its master key; the list stays closed without one.
         */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the list and the key, at logout. */
        void close();

        /**
         * @brief Seals under @p newKey from now on, the old key wiped; for a rotation (LocalVault::beginRotation).
         * @param newKey The master key that replaced the one this was opened with.
         */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether a list is open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return The entries, the last saved first. */
        const QVector<Entry>& entries() const { return entries_; }

        /** @return Whether a message with this id is saved, from any place. */
        bool containsMessage(const QString& messageId) const { return messageIds_.contains(messageId); }

        /** @return The entry under @p key, or null. */
        const Entry* find(const QString& key) const;

        /**
         * @brief Saves a message, at the top.
         * @param entry It; its texts are cleaned and cut to the limits.
         * @return false if closed, already saved, not a message, or the list is full.
         */
        bool add(Entry entry);

        /** @brief Takes a message off the list. */
        void remove(const QString& key);

        /**
         * @brief Sets when to be reminded of a message.
         * @param key The entry.
         * @param atMs When; 0 for never. A new time is shown again when it comes.
         */
        void setReminder(const QString& key, qint64 atMs);

        /** @brief Marks a reminder as shown. */
        void markReminded(const QString& key);

        /** @return The keys of reminders due by @p nowMs and not yet shown, the earliest first. */
        QStringList due(qint64 nowMs) const;

        /** @return When the next reminder not yet shown comes due; 0 for none. */
        qint64 nextReminderMs() const;

        /** @return Where an account's list lives. */
        static QString pathFor(const QString& accountId);

    signals:
        /** @brief An entry came, went or changed. */
        void changed();

    private:
        SavedMessages() = default;

        /** @brief An entry as it may be kept: ids that are ids, texts cut to the limits; false for one that is not. */
        static bool cleaned(Entry& entry);

        /** @brief Seals and writes the list. */
        void save() const;

        void reindex();

        QString accountId_;
        QByteArray masterKey_;
        QVector<Entry> entries_;
        QSet<QString> messageIds_;
    };
}
