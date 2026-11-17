/**
 * @file FriendsController.h
 * @brief Friends (Phase 17h): mutual friends on this server and across Plexus, kept only on this account's devices.
 * @author SashexSRB
 *
 * - A friend request and its answer are sealed DM message kinds on the ordinary DM path (this server's DMs, or a
 *   linked server's through Plexus), so the request gate and "Requests from other servers" cover them. Accepting
 *   pins both sides' keys as a contact link does; compared safety words mark the friend Verified.
 * - The list (friends, pending both ways, nicknames, status sharing) lives in the sealed sync log as one friends
 *   record, so every linked device has it and no server learns it.
 * - A friend's messages land in DMs, never in Requests; "Only friends" lets friend requests through and nothing else.
 *   The client applies both itself: servers only see ordinary DMs.
 * - Presence: friends on this server show the presence the server already shares. A friend on another server shows
 *   online, away or offline only when they turned sharing on for this account (sealed presence messages, each valid for
 *   a while; none fresh means offline). Sharing is off for every friend until turned on, per friend.
 * - Remove friend is silent; Block also removes the friendship. A friend whose server is no longer linked, or whose
 *   account is gone, stays listed with that state until removed.
 *
 * The UI (Friends page, Add friend pop-up, sidebar entry, context menus) only uses this class's public interface.
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <optional>

namespace synapsys::controller {

    /**
     * @class FriendsController
     * @brief The friends list, friend requests and status sharing.
     */
    class FriendsController : public QObject {
        Q_OBJECT
    public:
        /** @brief Most friends one account keeps (MAX_FRIENDS). */
        static constexpr int kMaxFriends = 1000;

        /** @brief What a listed person's state is, beyond being a friend. */
        enum class Reach {
            Ok,          ///< Reachable as usual.
            Unlinked,    ///< Their server is not linked any more ("<alias> is not linked any more").
            KeyHeld,     ///< Their server's key changed; messages held until the operator approves.
            Gone,        ///< The account was deleted or ended (Account gone).
        };

        /** @brief Shown presence. Unknown: a friend on another server who does not share it with this account. */
        enum class Presence { Unknown, Online, Away, Offline };

        /** @brief One friend. */
        struct Friend {
            QString fp;              ///< Their server's fingerprint; empty for this server.
            QString userId;          ///< Their account's id on their server.
            QString username;        ///< As their server names them (shown as username, or username@alias).
            QString alias;           ///< This server's alias for their server; empty for this server.
            QString nickname;        ///< This account's private nickname for them; empty for none.
            qint64 since = 0;        ///< When the friendship began (ms since the epoch).
            bool verified = false;   ///< Safety words compared.
            bool sharesStatus = false;   ///< They share online/away/offline with this account (other servers only).
            bool shareMyStatus = false;  ///< This account shares its status with them (other servers only).
            Presence presence = Presence::Unknown;
            Reach reach = Reach::Ok;

            /** @return The key this class names them by: "<fp>/<userId>" ("/<userId>" for this server). */
            QString key() const { return fp + QLatin1Char('/') + userId; }
        };

        /** @brief A friend request waiting for an answer, either way. */
        struct Pending {
            QString fp;
            QString userId;
            QString username;
            QString alias;
            qint64 at = 0;           ///< When it was sent or came.
            bool incoming = false;   ///< They asked this account (Accept / Ignore / Block); else this account asked them.

            QString key() const { return fp + QLatin1Char('/') + userId; }
        };

        explicit FriendsController(QObject* parent = nullptr) : QObject(parent) {}
        ~FriendsController() override = default;

        // --- The list ----------------------------------------------------------------------------------------------

        /** @return Every friend, in no particular order. */
        virtual QVector<Friend> friends() const = 0;

        /** @return Every pending request, both ways. */
        virtual QVector<Pending> pending() const = 0;

        /** @return The friend named by @p fp and @p userId, if they are one. */
        virtual std::optional<Friend> friendOf(const QString& fp, const QString& userId) const = 0;

        /** @return How many friends show Online or Away now (the sidebar's "n online"). */
        virtual int onlineCount() const = 0;

        /** @return The hubs this account shares with a friend, by name (the side panel's YOU SHARE). */
        virtual QStringList sharedHubs(const QString& fp, const QString& userId) const = 0;

        // --- Acting ------------------------------------------------------------------------------------------------

        /**
         * @brief Sends a friend request to @p who: a name on this server, name@alias for a linked server, or a contact
         *        link. The answer comes in requestDone().
         */
        virtual void addFriend(const QString& who) = 0;

        /** @brief Accepts an incoming request: both become friends and both sides' keys are pinned. */
        virtual void accept(const QString& fp, const QString& userId) = 0;

        /** @brief Drops an incoming request silently: the sender is not told. */
        virtual void ignore(const QString& fp, const QString& userId) = 0;

        /** @brief Withdraws a request this account sent (silently). */
        virtual void cancelRequest(const QString& fp, const QString& userId) = 0;

        /** @brief Ends a friendship silently. */
        virtual void remove(const QString& fp, const QString& userId) = 0;

        /** @brief Blocks the person (as the DM block does) and ends the friendship or drops their request. */
        virtual void block(const QString& fp, const QString& userId) = 0;

        /** @brief Sets this account's private nickname for a friend; empty clears it (at most 64 characters). */
        virtual void setNickname(const QString& fp, const QString& userId, const QString& nickname) = 0;

        /** @brief Turns sharing this account's status with a friend on another server on or off. */
        virtual void setShareMyStatus(const QString& fp, const QString& userId, bool share) = 0;

        /** @brief Opens (or starts) the direct conversation with a friend. */
        virtual void openConversation(const QString& fp, const QString& userId) = 0;

        /** @brief Opens the safety words for a friend (marks them Verified when they match). */
        virtual void compareSafetyWords(const QString& fp, const QString& userId) = 0;

        /** @return Whether a friend request could go to the server named by @p fp (it announces friend/v1). */
        virtual bool friendsReach(const QString& fp) const = 0;

        // --- Added by F1 (17h): not pure, so a fake for the UI harness needs none of them ----------------------------

        /** @return "Only friends" (Requests from other servers): friend requests come through, nothing else does. */
        virtual bool onlyFriends() const { return false; }

        /** @brief Sets "Only friends"; synced to this account's devices with the friends list. */
        virtual void setOnlyFriends(bool on) { Q_UNUSED(on) }

        /** @return Whether @p fp / @p userId has a request pending either way (for context menus). */
        virtual bool isPending(const QString& fp, const QString& userId) const {
            for (const Pending& p : pending())
                if (p.fp == fp && p.userId == userId) return true;
            return false;
        }

        /**
         * @brief The friend key of a person as the DM code names them (a store key: a userId here, or "r<tag>-<userId>"
         *        for a linked server's person): "<fp>/<userId>"; empty when their server is not known.
         */
        virtual QString keyOfPeer(const QString& peerKey) const { Q_UNUSED(peerKey) return QString(); }

    signals:
        /** @brief The list, a pending request or a presence changed. */
        void changed();

        /** @brief The outcome of addFriend(): empty @p error when the request went; else an error word (see the spec). */
        void requestDone(const QString& who, const QString& error);

        /** @brief A change to a listed person was refused (F1): @p error is an error word (limit-sharing, failed). */
        void actionRefused(const QString& fp, const QString& userId, const QString& error);

        /** @brief "Only friends" changed (F1). */
        void onlyFriendsChanged(bool on);
    };

}
