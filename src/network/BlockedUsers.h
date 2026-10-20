/**
 * @file BlockedUsers.h
 * @brief Whom the logged-in account blocked, as the server keeps it.
 * @author SashexSRB
 *
 * The server holds the list, so it follows the account to every device, and
 * enforces the part that must hold against a modified client: no direct
 * messages either way. Hiding the rest (messages, reactions, mentions,
 * typing, the member list, search hits) is this device's work, and every
 * place that hides asks here, by user id.
 */
#pragma once

#include <QHash>
#include <QJsonArray>
#include <QObject>
#include <QSet>
#include <QString>

namespace synapsys::network {

    /**
     * @class BlockedUsers
     * @brief The open account's blocks, by user id, with when each was made.
     */
    class BlockedUsers : public QObject {
        Q_OBJECT

    public:
        /** @brief How a blocked person's messages appear. */
        enum class Display { Placeholder, Hidden };

        /** @brief Most blocks one account may have; the server refuses more. */
        static constexpr int kMaxEntries = 1000;

        /** @return The one list, for the account that is logged in. */
        static BlockedUsers& instance();

        /**
         * @brief Takes the list a login carried, replacing whatever was there.
         * @param blocks [{userId, at}] as the server sends it; anything else in it is skipped.
         */
        void reset(const QJsonArray& blocks);

        /** @brief Forgets the list, at logout. */
        void clear();

        /**
         * @brief Applies one change the server announced to every session of the account.
         * @param userId Who was blocked or unblocked.
         * @param blocked Whether they are blocked now.
         * @param atMs When, for a block.
         */
        void apply(const QString& userId, bool blocked, qint64 atMs);

        /** @return Whether @p userId is blocked. Empty or unknown ids are not. */
        bool contains(const QString& userId) const { return !userId.isEmpty() && blocks_.contains(userId); }

        /** @return Whether anyone is blocked, so callers can skip their filtering cheaply. */
        bool isEmpty() const { return blocks_.isEmpty(); }

        /** @return How many are blocked. */
        int size() const { return static_cast<int>(blocks_.size()); }

        /** @return When @p userId was blocked, 0 if they are not. */
        qint64 blockedAt(const QString& userId) const { return blocks_.value(userId); }

        /** @return Every blocked id. */
        QList<QString> ids() const { return blocks_.keys(); }

        /** @return How blocked messages appear on this device. */
        Display display() const { return display_; }

        /** @brief Sets how blocked messages appear, and remembers it on this device. */
        void setDisplay(Display display);

        /**
         * @brief Records that the server refused a DM because @p userId blocked this account.
         *
         * Only a refusal tells; nothing announces a block to the person blocked.
         * Kept until logout, or until a DM from them gets through.
         */
        void noteBlockedBy(const QString& userId);

        /** @brief Forgets that @p userId blocked this account, once their messages arrive again. */
        void forgetBlockedBy(const QString& userId);

        /** @return Whether a refusal said @p userId blocked this account. */
        bool blockedBy(const QString& userId) const { return blockedBy_.contains(userId); }

    signals:
        /** @brief @p userId was blocked or unblocked; empty for the whole list at once. */
        void changed(const QString& userId);

        /** @brief How blocked messages appear changed. */
        void displayChanged();

        /** @brief A refusal said @p userId blocked this account, or that is forgotten. */
        void blockedByChanged(const QString& userId);

    private:
        BlockedUsers();

        QHash<QString, qint64> blocks_;
        QSet<QString> blockedBy_;
        Display display_ = Display::Placeholder;
    };
}
