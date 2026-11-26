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

#include <functional>

#include "src/model/PeerRef.h"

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
         *
         * A linked server's person comes as {server, userId, at} and is kept by their store
         * key; one whose server this device does not know yet waits (at most kMaxEntries) until resolvePending().
         *
         * @param blocks [{userId, at}] or [{server, userId, at}] as the server sends it; anything else in it is skipped.
         */
        void reset(const QJsonArray& blocks);

        /** @brief Turns a server's fingerprint into its tag (PeerRef.h); empty while it is not known. */
        using ServerResolver = std::function<QString(const QString& fingerprint)>;

        /** @brief Where a login's remote blocks learn their servers' tags. */
        void setServerResolver(ServerResolver resolver) { resolver_ = std::move(resolver); }

        /** @brief Takes the login's remote blocks whose servers became known (PlexusPeersStore::serversChanged). */
        void resolvePending();

        /** @return How many remote blocks still wait for their server. */
        int pendingCount() const { return static_cast<int>(pending_.size()); }

        /** @brief Forgets the list, at logout (the blocks kept on this device stay on disk; see LocalBlocks). */
        void clear();

        /** @brief Takes this device's own blocks (LocalBlocks, just opened) into the list. */
        void takeLocal(const QHash<QString, qint64>& local);

        /**
         * @brief Applies one change the server announced to every session of the account.
         * @param userId Who was blocked or unblocked.
         * @param blocked Whether they are blocked now.
         * @param atMs When, for a block.
         */
        void apply(const QString& userId, bool blocked, qint64 atMs);

        /** @return Whether the person with store key @p key (PeerRef.h) is blocked. Empty or unknown keys are not. */
        bool isBlocked(const QString& key) const { return !key.isEmpty() && blocks_.contains(key); }

        /** @return Whether @p who is blocked. Someone on this server has an empty serverKey. */
        bool isBlocked(const PeerRef& who) const { return isBlocked(who.key({})); }

        /** @return Whether the member a home model numbers @p userId is blocked; a linked server's number never is. */
        bool isBlocked(quint64 userId) const { return isBlocked(PeerRef{ {}, QString::number(userId), {} }); }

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

        /** @brief A login's block of a linked server's person whose server is not known yet. */
        struct Pending {
            QString fingerprint;
            QString userId;
            qint64 atMs = 0;
        };

        /** @return Whether it went in (or was there); false while its server is not known. */
        bool takeRemote(const Pending& p);

        QHash<QString, qint64> blocks_;
        QList<Pending> pending_;
        ServerResolver resolver_;
        QSet<QString> blockedBy_;
        Display display_ = Display::Placeholder;
    };
}
