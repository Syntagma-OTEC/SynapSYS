/**
 * @file HubController.h
 * @brief Plexus Hub on the client (17g-5, 17g-6a, 17g-6b, 17g-6d): the hubs this member sees, the open hub channel's
 *        history and live posts, its pins, threads and the open thread's replies, its members with their cards and ranks,
 *        the acts this account signs (posts with files, replies, moderation, roles, channels, an owner's move), those still
 *        waiting to send, a search of the open hub, what is unread, and a hub's move to another host (everything held for
 *        it follows, old posts verify through the former hosts' chain).
 *
 * A client only talks to its home server, which forwards to a hub's host over the link (decision D7: events on the
 * live lane, acts and membership over the queue). Every post is checked here before it is shown (D5); acts are signed
 * with the account's identity signing key, the one DeviceList::sign uses. What waits to send is kept on this device
 * (D12, HubStore); history never is.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPair>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>
#include <optional>

class QTimer;

namespace synapsys::controller {

    /**
     * @class HubController
     * @brief Keeps the hub state and speaks the hub frames; the widgets read it and ask through it.
     */
    class HubController : public QObject {
        Q_OBJECT
    public:
        /** @brief Who this client is, asked when needed (the session changes under it). */
        struct Identity {
            std::function<QByteArray()> serverKey;      ///< This server's identity key (32 bytes).
            std::function<QString()> userId;            ///< This account's id, decimal.
            std::function<QString()> username;
            std::function<QByteArray()> signPrivateKey; ///< The account's identity signing key (64 bytes).
            std::function<QByteArray()> signPublicKey;  ///< Its public half (32 bytes).
            std::function<QString()> accountId;         ///< For the hub file.
            std::function<QByteArray()> masterKey;      ///< What the hub file is sealed under.
            std::function<QString()> homeName;          ///< This server's name, shown for itself.
            std::function<QString()> homeIcon;          ///< This server's icon hash (in AvatarStore), shown for itself; empty for its letter.
            /** @brief This server's member by id as this client knows them (username, display name); nullopt when not known. */
            std::function<std::optional<QPair<QString, QString>>(const QString& userId)> localMember;
        };

        /** @brief A hub's members as far as they are fetched. */
        struct MembersState {
            int total = 0;
            QStringList admins;
            QHash<QString, hubwire::Rank> roles;     ///< memberKey() (fp empty for this server) -> owner, admin, moderator.
            QVector<hubwire::ServerEntry> servers;
            /** @brief Every card held per member (memberKey(), fp empty for this server): one per signing key, from the
             *         members list, history pages and events (left members' too), newest issuedAt per key. */
            QHash<QString, QVector<hubwire::Card>> cards;
            /** @brief Server keys from members' cards (17g-6d), for a server that left the hub: fp -> key, a few at most. */
            QHash<QString, QByteArray> leftKeys;
            QStringList order;                       ///< memberKey()s of the members list, as fetched.
            bool complete = false;                   ///< Every page is in (or kMembersMax reached).
            bool failed = false;                     ///< The host did not answer (HOST_OFFLINE).
            bool ranksOnly = false;                  ///< Only the first page was asked for, for the ranks.
            bool stale = false;                      ///< May be out of date (a reconnect, a members {} event): asked again when shown.
        };

        explicit HubController(QObject* parent = nullptr);

        /** @brief Where frames go (SocketManager::sendHubRequest); none sends nothing. */
        void setSender(std::function<bool(quint32, const QJsonObject&)> send) { send_ = std::move(send); }

        /** @brief Who this client is. */
        void setIdentity(Identity identity) { identity_ = std::move(identity); }

        // --- What the server says ---

        /** @brief One hub frame (0x1D) from the home server. */
        void onFrame(quint32 magic, const QJsonObject& obj);

        /** @brief Logged in (again): the list, the open channel, and acts that were on their way go again (D7). */
        void onConnected();

        /** @brief The account's keys are open: the hub file is read, and what waited goes again when connected. */
        void identityReady();

        /** @brief The connection ended: requests in flight are void. */
        void onDisconnected();

        /** @brief Signed out: everything forgotten, the waiting acts kept on disk. */
        void onSignedOut();

        /** @brief The linked servers changed (PEERS): posts checked again, names and badges again. */
        void peersChanged();

        // --- The hubs ---

        const QVector<hubwire::Hub>& hubs() const { return hubs_; }
        const hubwire::Hub* hub(const QString& hubKey) const;
        const hubwire::Channel* channel(const QString& hubKey, const QString& channelId) const;

        /** @return Whether the Hubs tab shows (D2): this server hosts or takes part in a hub this member sees. */
        bool anyHub() const { return !hubs_.isEmpty(); }

        /** @return Unread posts in a joined channel (D10). */
        int unread(const QString& hubKey, const QString& channelId) const;

        /** @return Whether any joined hub channel has unread posts: the Hubs tab's dot. */
        bool anyUnread() const;

        /** @return The host's name as shown: this server's name for a hub hosted here, else its alias here. */
        QString hostName(const hubwire::Hub& hub) const;

        /** @return The host's identity key; empty when it is not known. */
        QByteArray hostKey(const hubwire::Hub& hub) const;

        /** @return The host keys a hub's posts and cards may bind (protocol 68): the current host's and the former hosts' a
         *          verified chain vouched for. */
        hubwire::HostKeys hostKeys(const QString& hubKey) const;

        /** @return The name of the server a moving hub goes to: this server's, a linked one's alias, else the frame's alias
         *          as a host-vouched name (vouchedName()). */
        QString moveTargetName(const hubwire::Hub& hub) const;

        /** @return This server's fingerprint. */
        QString ownFingerprint() const;

        // --- The open channel ---

        /**
         * @brief Opens a joined hub's channel: its newest page of history, its members, everything marked read.
         * @return false when there is no such joined hub or channel.
         */
        bool open(const QString& hubKey, const QString& channelId);

        /** @brief Nothing is open any more. */
        void close();

        QString openHub() const { return openHub_; }
        QString openChannel() const { return openChannel_; }
        bool isOpen() const { return !openHub_.isEmpty(); }

        /** @return The open channel's posts, oldest first. */
        QVector<hubwire::Post> posts() const { return posts_.values().toVector(); }

        /** @return How a post of the open channel stands with its signatures. */
        hubwire::Check checkOf(qint64 seq) const { return checks_.value(seq, hubwire::Check::NoCard); }

        /** @return Whether older history is there to load. */
        bool hasOlder() const { return more_; }

        /** @return Whether the open channel's history was asked for and the host has not answered with any. */
        bool historyMissing() const { return historyFailed_ && posts_.isEmpty(); }

        /** @return Whether a page of history is on its way. */
        bool historyLoading() const { return historyPending_; }

        /** @brief Asks for the page before the oldest post held. */
        void loadOlder();

        /** @return A hub's members as fetched. */
        const MembersState& members(const QString& hubKey) const;

        /** @return A member's newest card that verifies (issuedAt), for the shown name and picture; nullptr for none. */
        const hubwire::Card* card(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return Whether a member is a hub admin or the owner. */
        bool isAdmin(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return A member's rank in a hub (E1): the host's word from the members list and role events. */
        hubwire::Rank rankOf(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return This account's rank in a hub. */
        hubwire::Rank myRank(const QString& hubKey) const;

        /** @return Whether a member is this account. */
        bool isSelf(const QString& fp, const QString& userId) const;

        /** @return Whether this account may post in a channel: any text channel; an announcement one as admin or owner. */
        bool mayPost(const QString& hubKey, const QString& channelId) const;

        /** @return A member's server as the host reports it; nullptr when not known. */
        const hubwire::ServerEntry* server(const QString& hubKey, const QString& fp) const;

        /** @return A server's shown name in a hub (D11): this server's name, a linked server's alias here, else the host's alias. */
        QString serverName(const QString& hubKey, const QString& fp) const;

        /** @return An alias only a host vouches for, as shown (vouchedName() against the names this client uses). */
        QString vouched(const QString& alias, const QString& fp) const;

        /** @return This server's own name. */
        QString homeName() const;

        /** @return A server's identity key in a hub, for its badge: own, linked, or as the host reports it. */
        QByteArray serverKeyOf(const QString& hubKey, const QString& fp) const;

        /** @return A server's icon hash in a hub: a linked server's from PEERS, else the host's report; empty for none. */
        QString serverIconOf(const QString& hubKey, const QString& fp) const;

        /** @return The acts of this account waiting in a channel, oldest first (posts only: what the list shows). */
        QVector<hubwire::WaitingOp> waitingPosts(const QString& hubKey, const QString& channelId) const;

        /** @return A waiting act by its id; nullptr when there is none. */
        const hubwire::WaitingOp* waitingOp(const QString& opId) const;

        // --- Pins and threads of the open channel (protocol 65) ---

        /** @brief A page-wise list of the open channel's posts: its pins, or its threads' roots. */
        struct ListState {
            QVector<hubwire::Post> posts;            ///< Pins newest first; roots by newest reply first.
            QHash<QString, hubwire::Check> checks;   ///< By postId.
            bool more = false;
            bool pending = false;
            bool loaded = false;                     ///< A first page came.
            bool failed = false;                     ///< The host did not answer.
            qint64 asked = 0;                        ///< Where the page on its way starts: 0 for the first.
            qint64 next = 0;                         ///< Pins: where the next page starts (offset + posts.size()).
            bool shown = false;                      ///< Its page is shown: events refetch it then, and only then.
            bool dirty = false;                      ///< Asked again while a page was on its way: once more after it.
        };

        /** @brief The Pinned page shows (its first page is asked for) or not (what it held is dropped). */
        void setPinsShown(bool shown);

        /** @brief The Threads page shows (its first page is asked for) or not (what it held is dropped). */
        void setThreadsShown(bool shown);

        /** @brief Asks for the open channel's pins from the first, while the page shows; once more after one on its way. */
        void fetchPins();

        /** @brief Asks for the next page of pins. */
        void loadMorePins();

        const ListState& pins() const { return pins_; }

        /** @brief Asks for the open channel's threads, newest reply first. */
        void fetchThreads();

        /** @brief Asks for the next page of threads. */
        void loadMoreThreads();

        const ListState& threads() const { return threads_; }

        /** @brief Forgets the pins and threads asked for; whether their pages show stays when @p keepShown. */
        void dropLists(bool keepShown = false);

        /** @return Whether a hub's ranks are known here (a members page came, or is on its way). */
        bool ranksKnown(const QString& hubKey) const;

        /** @brief Asks for a hub's first members page for its ranks alone, when they are not known (17g-6a review 4). */
        void fetchRanks(const QString& hubKey);

        /** @brief The members page beside the open channel shows: its list is asked for again when stale or not all in. */
        void setMembersShown(bool shown);

        /** @brief Asks for the open channel's newest page and its hub's members again (after an operator block). */
        void reloadOpen();

        /** @return A member's server fingerprint as the wire writes it (this server's own for empty). */
        QString wireFingerprint(const QString& fp) const { return wireFp(fp); }

        /**
         * @brief Opens a root's thread: the root on top, its replies asked for.
         * @return false when the root is not held (in the list, the pins or the threads) or is itself a reply.
         */
        bool openThread(const QString& rootPostId);

        /** @brief The open thread closes. */
        void closeThread();

        /** @return The open thread's root postId; empty for none. */
        QString openThreadRoot() const { return threadRoot_; }

        /** @return The open thread's root as held; nullopt for none. */
        std::optional<hubwire::Post> threadRootPost() const { return threadRootPost_; }

        /** @return How the open thread's root stands with its signatures. */
        hubwire::Check threadRootCheck() const { return threadRootCheck_; }

        /** @return The open thread's replies, oldest first. */
        QVector<hubwire::Post> replies() const { return replies_.values().toVector(); }

        /** @return How a reply of the open thread stands with its signatures. */
        hubwire::Check replyCheckOf(qint64 seq) const { return replyChecks_.value(seq, hubwire::Check::NoCard); }

        /** @return Whether older replies are there to load. */
        bool hasOlderReplies() const { return repliesMore_; }

        /** @return Whether a page of replies is on its way. */
        bool repliesLoading() const { return repliesPending_; }

        /** @brief Asks for the page of replies before the oldest held. */
        void loadOlderReplies();

        /** @return This account's replies waiting in the open thread, oldest first. */
        QVector<hubwire::WaitingOp> waitingReplies() const;

        /** @return A post of the open channel's list or the open thread (reply or root) by id; nullopt otherwise. */
        std::optional<hubwire::Post> heldPost(const QString& postId) const;

        /** @return A post of the open channel by id: the list's, the open thread's (root or reply), a pin or a root listed. */
        std::optional<hubwire::Post> findPost(const QString& postId) const;

        // --- Acts ---

        /** @brief Why an act could not be made. */
        enum class ActError { None, Empty, TooLong, NotAllowed, NoKey, NotFound, Full, Moving };

        /** @brief Posts @p text in the open channel, with the files it names (protocol 66: ids as the host keeps them). */
        ActError post(const QString& text, const QVector<hubwire::FileRef>& files = {});

        /** @brief Edits one of this account's posts in the open channel; @p files are those it keeps (never one it lacked). */
        ActError edit(const QString& postId, const QString& text, const QVector<hubwire::FileRef>& files = {});

        /** @brief Deletes one of this account's posts in the open channel. */
        ActError remove(const QString& postId);

        /** @brief Adds or takes back this account's reaction on a post of the open channel. */
        ActError react(const QString& postId, const QString& emoji, bool on);

        /** @brief Replies in the open thread, with the files it names. */
        ActError reply(const QString& text, const QVector<hubwire::FileRef>& files = {});

        /** @brief Takes another's post (or reply) of the open channel down: moderators and up, lower-ranked authors (E2). */
        ActError removeOther(const QString& postId);

        /** @brief Pins or unpins a main post of the open channel: moderators and up (E7: at most kPinsMax). */
        ActError setPinned(const QString& postId, bool on);

        /** @brief Gives a member a rank: admin, moderator, or member to take a role away (E2). */
        ActError setRank(const QString& hubKey, const QString& fp, const QString& userId, hubwire::Rank to);

        /** @brief Takes a member out of a hub; they may join again (E4). */
        ActError kick(const QString& hubKey, const QString& fp, const QString& userId);

        /** @brief Bans a member from a hub, with their posts there when @p removePosts (E4). */
        ActError ban(const QString& hubKey, const QString& fp, const QString& userId, bool removePosts);

        /** @brief Lifts a ban. */
        ActError unban(const QString& hubKey, const QString& fp, const QString& userId);

        /**
         * @brief A signed channel act of a hub admin from any server (C6).
         * @param sub add, rename, remove or move.
         * @param channel The channel renamed, removed or moved; empty for add.
         * @param name add and rename.
         * @param type add: text, announcement, voice or streaming (protocol 67).
         * @param position move (and add when wanted); -1 for none.
         */
        ActError channelAct(const QString& hubKey, const QString& sub, const QString& channel, const QString& name, const QString& type,
                            int position);

        /** @brief The host's operator keeps a hub hosted here as Settings does (HUB_CHANNEL, unsigned, audited). */
        void operatorChannel(const QJsonObject& body);

        /** @return Whether this account may keep a hub's channels with signed acts (admins and up). */
        bool mayEditChannels(const QString& hubKey) const;

        /** @brief The owner moves a hub to one of its servers (protocol 68, M1): a signed act, "move:<fp>". */
        ActError move(const QString& hubKey, const QString& targetFp);

        /** @brief The owner cancels a hub's move until the switch (signed movecancel). */
        ActError cancelMove(const QString& hubKey);

        /** @return Whether this account owns a hub (its rank as the host says it). */
        bool isOwner(const QString& hubKey) const { return myRank(hubKey) == hubwire::Rank::Owner; }

        /** @brief Takes back a waiting act: from the link queue while it waits (HUB_UNSEND), or here once it failed. */
        void unsend(const QString& opId);

        /**
         * @brief Sends a failed act again: a new opId, signed again with a new time (D12). One that names files asks for
         *        them to be uploaded again first (reuploadWanted): its files went with the queue it waited in (F2).
         */
        void retry(const QString& opId);

        /**
         * @brief Sends a failed post or reply again with its files uploaded anew: @p text names the new ids, @p files lists
         *        them (same blobs, so the same hashes); a new opId, signed again.
         */
        void retryWith(const QString& opId, const QString& text, const QVector<hubwire::FileRef>& files);

        /** @brief Asks to join a hub (queued to its host). */
        void join(const QString& hubKey);

        /** @brief Leaves a joined hub. */
        void leave(const QString& hubKey);

        /** @brief Asks for the list again. */
        void refresh();

        /** @brief Asks for a member's picture from the host when it is not held. */
        void wantPicture(const QString& hubKey, const hubwire::Card& card);

        /** @brief For the UI harness: loads acts as if read from the hub file. */
        void setWaitingForTest(const QVector<hubwire::WaitingOp>& ops);

        // --- Search of the open hub (protocol 66, F6) ---

        /** @brief An open search: what it asked, what came, and how it stands. */
        struct SearchState {
            hubwire::SearchRequest request;
            QVector<hubwire::Found> found;           ///< Newest first.
            QHash<QString, hubwire::Check> checks;   ///< By postId.
            int total = 0;
            bool more = false;
            bool pending = false;
            bool loaded = false;                     ///< A first page came (or an error).
            QString error;                           ///< The first page's error word; empty when it came.
            QString moreError;                       ///< A later page's error word: what was found stays.
            int asked = 0;                           ///< The offset of the page on its way.
            int next = 0;                            ///< Where the next page starts (offset + posts.size()).
        };

        /** @brief Searches the open hub from the first page; one that asks for nothing clears the search. */
        void search(const hubwire::SearchRequest& request);

        /** @brief Asks for the next page of the open search. */
        void loadMoreSearch();

        /** @brief Forgets the open search. */
        void clearSearch();

        const SearchState& searchState() const { return search_; }

        /** @return How a post found stands with its signatures, checked in the channel it is in. */
        hubwire::Check searchCheckOf(const QString& postId) const { return search_.checks.value(postId, hubwire::Check::NoCard); }

    signals:
        /** @brief The list of hubs, a hub's channels or a host's state changed. */
        void hubsChanged();

        /** @brief The open channel's posts or their checks changed: all of them. */
        void postsChanged();

        /** @brief One post of the open channel changed (an event): @p added when it is new. */
        void postChanged(qint64 seq, bool added);

        /** @brief A hub's members changed. */
        void membersChanged(const QString& hubKey);

        /** @brief The waiting acts changed. */
        void waitingChanged();

        /** @brief What is unread changed. */
        void unreadChanged();

        /** @brief A join was answered with an error (the error word). */
        void joinFailed(const QString& hubKey, const QString& error);

        /** @brief An act other than a post failed (edit, delete, reaction): the error word. */
        void actFailed(const QString& op, const QString& error);

        /** @brief A member's picture was stored (AvatarStore). */
        void pictureStored(const QString& hash);

        /** @brief The open channel's pins changed (a page came, or a pin or unpin). */
        void pinsChanged();

        /** @brief The open channel's threads list changed. */
        void threadsChanged();

        /** @brief The open thread changed: all of it (opened, closed, a page, a check). */
        void threadChanged();

        /** @brief One reply of the open thread changed (an event): @p added when it is new. */
        void replyChanged(qint64 seq, bool added);

        /** @brief This account was taken out of a hub (HUB_OUT): removed or banned. */
        void outOfHub(const QString& hubName, const QString& reason);

        /** @brief The host's operator's HUB_CHANNEL was answered: empty for success, else the error word. */
        void channelAnswered(const QString& error);

        /** @brief A failed post or reply with files wants them uploaded again before it is sent again (retryWith()). */
        void reuploadWanted(const QString& opId);

        /** @brief The open search changed: a page came, it failed, or it was cleared. */
        void searchChanged();

        /** @brief A hub's host answers again after it was away: what failed meanwhile may be asked again. */
        void hostBack(const QString& hubKey);

        /**
         * @brief A hub moved to another host (HUB_MOVED, or the list naming it under a new host with proof of the move):
         *        everything held for @p oldKey is held for @p newKey now.
         */
        void hubMoved(const QString& oldKey, const QString& newKey);

        /**
         * @brief The owner's move was taken (HUB_OP_RESPONSE or HUB_OP_STATE stored): to @p targetFp (wire form), and the
         *        servers of the hub with no link to it, which leave the hub at the switch (empty for this server).
         */
        void moveStarted(const QString& hubKey, const QString& targetFp, const QStringList& unlinked);

    private:
        void send(quint32 magic, const QJsonObject& body);
        void onList(const QJsonObject& obj);
        void onHistory(const QJsonObject& obj);
        void onMembers(const QJsonObject& obj);
        void onOpAnswer(const QJsonObject& obj);
        void onOpState(const QJsonObject& obj);
        void onEvent(const QJsonObject& obj);
        void onAvatar(const QJsonObject& obj);
        void onPins(const QJsonObject& obj);
        void onThreads(const QJsonObject& obj);
        void onThreadHistory(const QJsonObject& obj);
        void onOut(const QJsonObject& obj);
        void onMoved(const QJsonObject& obj);

        /**
         * @brief Re-keys everything held for (@p oldFp, @p hub) to (@p newFp, @p hub) (C1): the list's entry, members, read
         *        positions, reactions and pictures asked, waiting acts (those still on their way were signed for the old host:
         *        Not sent, MOVED, for Retry), the open channel (asked again: its posts verify through the new chain).
         */
        void rekey(const QString& oldFp, const QString& hub, const QString& newFp, const QString& alias);

        /**
         * @brief Hubs the list names under another host than what is held (moved while away, or a MOVED answer): their
         *        holders follow, into a joined entry whose id no other host's joined entry has, but only on proof of the
         *        move (17g-7, review E-M2): the list before said the hub was moving there, or the new host's verified
         *        chain names the old host. Otherwise the pair waits in pendingMoves_ for that chain (its members are asked
         *        for, whose page brings it) and is followed nowhere until then.
         */
        void adoptMoves(const QVector<hubwire::Hub>& before);

        /** @brief A chain verified for @p hubKey: a move waiting for it to name the old host is followed now. */
        void adoptProven(const QString& hubKey);

        /** @brief The hub event "reload" (protocol 69), once for a burst: what is held of the open hub goes, asked again. */
        void reloadHeld();

        /** @brief A page's hosts:[...] (protocol 68): kept for the hub when the chain verifies to its current host. */
        void takeHosts(const QString& hubKey, const QJsonObject& obj);

        /** @brief A MOVED answer to one of this account's acts names where the hub went: the list is asked for, and held
         *         things follow when it names the hub there (adoptMoves(); the answer alone is the old host's word). */
        void followMoved(const QString& hostFp, const QString& hub, const QJsonObject& obj);

        /** @brief The owner's move act stored: moveStarted() with the answer's unlinked servers. */
        void moveStartedFrom(const hubwire::WaitingOp& op, const QJsonObject& obj);

        /** @brief A reply's event: into the open thread, and its root's count wherever the root is held. */
        void onReplyEvent(const QString& hubKey, const QString& channelId, hubwire::Post post, const QJsonObject& root);

        /** @brief A root's replies summary changed: the list's copy, the open thread's and the threads list's. */
        void setRootReplies(const QString& postId, int count, qint64 last);

        /** @brief Asks for a page of the open thread. */
        void fetchThread(qint64 before);

        /** @brief Takes in a reply of the open thread; false when nothing shown changed. */
        bool takeReply(hubwire::Post post, bool fromEvent);

        /** @return A page of pins or roots as read and checked. */
        QVector<hubwire::Post> takeListPage(const QJsonArray& list, QHash<QString, hubwire::Check>& checks, int max);

        /** @return A member act's target fp as the wire writes it: this server's fingerprint for its own people. */
        QString wireFp(const QString& fp) const;

        /** @brief Asks for the open channel's newest page. */
        void fetchNewest();

        /** @brief Asks for a hub's members from the start. */
        void fetchMembers(const QString& hubKey);

        /**
         * @brief Checks the posts of the open channel again (every list), or only those of @p author (a memberKey()).
         * @return Whether any check, or any post (a forged edit taken off), changed.
         */
        bool recheck(const QString& author = QString());

        /** @return One post's check against what is held, in the open channel. */
        hubwire::Verdict verifyPost(const hubwire::Post& post) const;

        /** @return One post's check against what is held, in a channel of a hub. */
        hubwire::Verdict verifyPostIn(const QString& hubKey, const QString& channelId, const hubwire::Post& post) const;

        void onSearch(const QJsonObject& obj);

        /** @brief Takes off an edit that does not verify from a post that does (finding 10, review 2). */
        static void stripForgedEdit(hubwire::Post& post, const hubwire::Verdict& verdict);

        /** @brief Asks for a page of the open search from @p offset. */
        void askSearch(int offset);

        /** @brief Keeps the cards a history page or an event brought, for the posts' checks. */
        void takeCards(const QString& hubKey, const QJsonArray& cards);

        /** @brief Sets "mine" on a post's reactions from this account's own acts, for a hub hosted elsewhere (the host
         *         says mine only to its own members). */
        void markMine(hubwire::Post& post) const;

        /** @brief Takes in a post of the open channel (history or event); false when nothing shown changed. */
        bool takePost(hubwire::Post post, bool fromEvent);

        /** @brief Adds a card to a hub's cards (one per signing key, the newest kept); false when nothing held changed. */
        bool addCard(const QString& hubKey, hubwire::Card card);

        /** @return Whether a held card verifies and, for this server's own people in a hub hosted elsewhere, matches what
         *          this client knows of them (finding 2). */
        bool cardOk(const QString& hubKey, const hubwire::Card& card) const;

        /** @return The author's server key for checks (D5). */
        hubwire::ServerKey authorKey(const QString& hubKey, const QString& fp) const;

        /** @return Whether the post settles one of this account's waiting posts in a hub (stored): it is dropped then. */
        bool settle(const QString& hubKey, const QString& postId);

        /** @brief Marks a channel read, the oldest position going when the cap is reached. */
        void setRead(const QString& channelKey, qint64 seq);

        /** @brief Sends what was taken back while offline. */
        void sendUnsends();

        /** @brief Normalizes a fingerprint: this server's own becomes empty. */
        QString ownOrFp(const QString& fp) const;

        /** @brief What a refusal or an expiry does to the waiting act at @p index (findings 4b, 4c, 12). */
        void refuseOrExpire(int index, hubwire::WaitingOp::State state, const QString& error);

        /** @brief Makes, signs, keeps and sends one act in the open channel. */
        ActError act(const QString& op, const QString& postId, const QString& text, const QString& emoji,
                     const QVector<hubwire::FileRef>& files = {});

        /** @brief Makes, signs, keeps and sends one act in a hub (hub, ids, time filled in here). */
        ActError actIn(const QString& hubKey, hubwire::WaitingOp w);

        /** @brief Signs @p op again with a new time. */
        bool sign(hubwire::WaitingOp& op) const;

        /** @brief Marks a channel read up to its newest post. */
        void markRead(const QString& hubKey, const QString& channelId);

        /** @brief Opens the hub file for the account logged in, once. */
        void loadStore();

        /** @brief Writes the hub file a moment later. */
        void saveSoon();
        void save();

        /** @brief Turns acts queued longer than kQueueLifeMs into expired ones. */
        void expireOld();

        std::function<bool(quint32, const QJsonObject&)> send_;
        Identity identity_;

        QVector<hubwire::Hub> hubs_;
        bool listPending_ = false;
        bool listAgain_ = false;

        QString openHub_;
        QString openChannel_;
        QMap<qint64, hubwire::Post> posts_;
        QHash<qint64, hubwire::Check> checks_;
        bool more_ = false;
        bool historyPending_ = false;
        bool historyFailed_ = false;
        qint64 historyBefore_ = 0;
        int emptyPages_ = 0;                     ///< Older pages in a row that showed nothing (only removed posts, replies).

        QHash<QString, MembersState> members_;
        QHash<QString, int> membersPending_;      ///< Hub key -> offset asked for.
        QSet<QString> picturesAsked_;             ///< "<hubKey>|<hash>".
        QSet<QString> myReactions_;               ///< "<hubKey>|<postId>|<emoji>" this account reacted with, as seen here.
        mutable QHash<QString, bool> cardOk_;     ///< "<hubKey>|<memberKey>|<signPub>|<issuedAt>" -> verified.
        QStringList readOrder_;                   ///< reads_' keys, oldest first, for the cap.
        QVector<hubwire::WaitingOp> unsend_;      ///< Taken back while offline.
        int picturesInFlight_ = 0;

        ListState pins_;
        ListState threads_;
        int pinsInFlight_ = 0;                    ///< HUB_PINS asked and not answered: only the newest answer counts.
        QSet<QString> membersDirty_;              ///< Hubs whose members were asked for again while a fetch was on its way.
        bool membersShown_ = false;               ///< The members page beside the open channel shows.
        int threadsInFlight_ = 0;
        QString threadRoot_;
        std::optional<hubwire::Post> threadRootPost_;
        hubwire::Check threadRootCheck_ = hubwire::Check::NoCard;
        QMap<qint64, hubwire::Post> replies_;
        QHash<qint64, hubwire::Check> replyChecks_;
        bool repliesMore_ = false;
        bool repliesPending_ = false;
        qint64 repliesBefore_ = 0;

        SearchState search_;
        bool searchWire_ = false;                 ///< A HUB_SEARCH is on the wire (one at a time).
        QJsonObject searchWireBody_;              ///< What it asked, to match its answer.
        QJsonObject searchQueued_;                ///< The newest asked meanwhile; goes when the answer comes (the older is dropped).
        int searchRetries_ = 0;                   ///< RATE_LIMITED answers to the page asked, each asked again later.
        quint64 searchGeneration_ = 0;            ///< Moves on with every page asked: a retry of before does nothing.

        /** @brief Times a page is asked again after RATE_LIMITED (an index building, a budget spent) before it fails. */
        static constexpr int kSearchRetries = 8;

        QVector<hubwire::WaitingOp> waiting_;
        QHash<QString, qint64> reads_;
        QString storeAccount_;
        QTimer* saveTimer_ = nullptr;
        QTimer* expiryTimer_ = nullptr;
        bool connected_ = false;

        // Protocol 68:
        QHash<QString, QHash<QString, QByteArray>> formerHosts_;   ///< Hub key -> former hosts' keys by fingerprint (a verified chain).
        QHash<QString, QByteArray> chainSeen_;                     ///< Hub key -> the chain last verified, as it came, with the host key.

        // 17g-7:
        QHash<QString, QString> pendingMoves_;    ///< New hub key -> the old host (fp) a list named it away from, waiting for proof.
        QPair<QString, QString> reopen_;          ///< The new hub key and channel to open again once its move is proven (it was open).
        mutable QHash<QByteArray, hubwire::Verdict> verdicts_;   ///< verdictKey() -> its verdict (review E-M1), cleared at kVerdictsKept.
        QTimer* reloadTimer_ = nullptr;           ///< Coalesces "reload" events of the open hub.
        QString reloadHub_;                       ///< The hub a reload is due for.
        int reloadWaits_ = 0;                     ///< Times the reload waited for a page on its way.

        /** @brief Verdicts kept before the cache starts again (each a 32-byte key). */
        static constexpr int kVerdictsKept = 20000;
    };
}
