/**
 * @file MemberNotes.h
 * @brief Private notes one account keeps about other people, shown on their member card.
 * @author SashexSRB
 *
 * Kept on this device only and sealed under the account's master key, like
 * favourite channels: what someone writes about another person is theirs
 * alone, so it never goes to the server.
 */
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>

namespace synapsys::network {

    /**
     * @class MemberNotes
     * @brief The open account's notes, by user id.
     */
    class MemberNotes : public QObject {
        Q_OBJECT

    public:
        /** @brief Longest note, in characters; anything past it is cut. */
        static constexpr int kMaxLength = 256;

        /** @brief Most notes kept; a new one past it is refused. */
        static constexpr int kMaxEntries = 2000;

        /** @return The one store, for the account that is open. */
        static MemberNotes& instance();

        /**
         * @brief Opens an account's notes, once its master key is known.
         * @param accountId The account.
         * @param masterKey Its master key; the notes stay closed without one.
         */
        void open(const QString& accountId, const QByteArray& masterKey);

        /** @brief Forgets the notes and the key, at logout. */
        void close();

        /**
         * @brief Seals under @p newKey from now on, the old key wiped; for a rotation (LocalVault::beginRotation).
         * @param newKey The master key that replaced the one this was opened with.
         */
        void replaceKey(const QByteArray& newKey);

        /** @return Whether notes are open. */
        bool isOpen() const { return !accountId_.isEmpty(); }

        /** @return The note about @p userId, empty if there is none. */
        QString note(const QString& userId) const { return notes_.value(userId); }

        /** @return Every note, by user id (the sync log reads them all). */
        const QHash<QString, QString>& notes() const { return notes_; }

        /**
         * @brief Sets or, when @p text is blank, removes the note about someone.
         * @param userId A positive user id.
         * @param text The note; control characters other than line breaks are dropped, and it is cut to kMaxLength.
         * @return true if it was kept; false if closed, not an id, or a new note past kMaxEntries.
         */
        bool setNote(const QString& userId, const QString& text);

        /** @return @p text as it would be kept: no control characters but line breaks, trimmed, at most kMaxLength. */
        static QString cleaned(const QString& text);

        /** @return Where an account's notes live. */
        static QString pathFor(const QString& accountId);

    signals:
        /** @brief The note about @p userId changed. */
        void changed(const QString& userId);

    private:
        MemberNotes() = default;

        /** @brief Seals and writes the notes. */
        void save() const;

        QString accountId_;
        QByteArray masterKey_;
        QHash<QString, QString> notes_;
    };
}
