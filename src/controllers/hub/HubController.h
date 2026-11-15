/**
 * @file HubController.h
 * @brief Plexus Hub on the client (17g-5): the hubs this member sees, the open hub channel's history and live posts,
 *        its members and their cards, the acts this account signs, those still waiting to send, and what is unread.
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
            /** @brief This server's member by id as this client knows them (username, display name); nullopt when not known. */
            std::function<std::optional<QPair<QString, QString>>(const QString& userId)> localMember;
        };

        /** @brief A hub's members as far as they are fetched. */
        struct MembersState {
            int total = 0;
            QStringList admins;
            QVector<hubwire::ServerEntry> servers;
            /** @brief Every card held per member (memberKey(), fp empty for this server): one per signing key, from the
             *         members list, history pages and events (left members' too), newest issuedAt per key. */
            QHash<QString, QVector<hubwire::Card>> cards;
            QStringList order;                       ///< memberKey()s of the members list, as fetched.
            bool complete = false;                   ///< Every page is in (or kMembersMax reached).
            bool failed = false;                     ///< The host did not answer (HOST_OFFLINE).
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

        /** @return Whether a member is a hub admin (17g-5: the creator). */
        bool isAdmin(const QString& hubKey, const QString& fp, const QString& userId) const;

        /** @return Whether this account may post in a channel: any text channel; an announcement one as a hub admin. */
        bool mayPost(const QString& hubKey, const QString& channelId) const;

        /** @return A member's server as the host reports it; nullptr when not known. */
        const hubwire::ServerEntry* server(const QString& hubKey, const QString& fp) const;

        /** @return A server's shown name in a hub (D11): this server's name, a linked server's alias here, else the host's alias. */
        QString serverName(const QString& hubKey, const QString& fp) const;

        /** @return A server's identity key in a hub, for its badge: own, linked, or as the host reports it. */
        QByteArray serverKeyOf(const QString& hubKey, const QString& fp) const;

        /** @return A server's icon hash in a hub: a linked server's from PEERS, else the host's report; empty for none. */
        QString serverIconOf(const QString& hubKey, const QString& fp) const;

        /** @return The acts of this account waiting in a channel, oldest first (posts only: what the list shows). */
        QVector<hubwire::WaitingOp> waitingPosts(const QString& hubKey, const QString& channelId) const;

        /** @return A waiting act by its id; nullptr when there is none. */
        const hubwire::WaitingOp* waitingOp(const QString& opId) const;

        // --- Acts ---

        /** @brief Why an act could not be made. */
        enum class ActError { None, Empty, TooLong, NotAllowed, NoKey, NotFound, Full };

        /** @brief Posts @p text in the open channel. */
        ActError post(const QString& text);

        /** @brief Edits one of this account's posts in the open channel. */
        ActError edit(const QString& postId, const QString& text);

        /** @brief Deletes one of this account's posts in the open channel. */
        ActError remove(const QString& postId);

        /** @brief Adds or takes back this account's reaction on a post of the open channel. */
        ActError react(const QString& postId, const QString& emoji, bool on);

        /** @brief Takes back a waiting act: from the link queue while it waits (HUB_UNSEND), or here once it failed. */
        void unsend(const QString& opId);

        /** @brief Sends a failed act again: a new opId, signed again with a new time (D12). */
        void retry(const QString& opId);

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

    private:
        void send(quint32 magic, const QJsonObject& body);
        void onList(const QJsonObject& obj);
        void onHistory(const QJsonObject& obj);
        void onMembers(const QJsonObject& obj);
        void onOpAnswer(const QJsonObject& obj);
        void onOpState(const QJsonObject& obj);
        void onEvent(const QJsonObject& obj);
        void onAvatar(const QJsonObject& obj);

        /** @brief Asks for the open channel's newest page. */
        void fetchNewest();

        /** @brief Asks for a hub's members from the start. */
        void fetchMembers(const QString& hubKey);

        /** @brief Checks every post of the open channel again. */
        void recheck();

        /** @return One post's check against what is held. */
        hubwire::Verdict verifyPost(const hubwire::Post& post) const;

        /** @brief Keeps the cards a history page or an event brought, for the posts' checks. */
        void takeCards(const QString& hubKey, const QJsonArray& cards);

        /** @brief Sets "mine" on a post's reactions from this account's own acts, for a hub hosted elsewhere (the host
         *         says mine only to its own members). */
        void markMine(hubwire::Post& post) const;

        /** @brief Takes in a post of the open channel (history or event); false when nothing shown changed. */
        bool takePost(hubwire::Post post, bool fromEvent);

        /** @brief Adds a card to a hub's cards (one per signing key, the newest kept). */
        void addCard(const QString& hubKey, hubwire::Card card);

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

        /** @brief Makes, signs, keeps and sends one act. */
        ActError act(const QString& op, const QString& postId, const QString& text, const QString& emoji);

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

        QHash<QString, MembersState> members_;
        QHash<QString, int> membersPending_;      ///< Hub key -> offset asked for.
        QSet<QString> picturesAsked_;             ///< "<hubKey>|<hash>".
        QSet<QString> myReactions_;               ///< "<hubKey>|<postId>|<emoji>" this account reacted with, as seen here.
        mutable QHash<QString, bool> cardOk_;     ///< "<hubKey>|<memberKey>|<signPub>|<issuedAt>" -> verified.
        QStringList readOrder_;                   ///< reads_' keys, oldest first, for the cap.
        QVector<hubwire::WaitingOp> unsend_;      ///< Taken back while offline.
        int picturesInFlight_ = 0;

        QVector<hubwire::WaitingOp> waiting_;
        QHash<QString, qint64> reads_;
        QString storeAccount_;
        QTimer* saveTimer_ = nullptr;
        QTimer* expiryTimer_ = nullptr;
        bool connected_ = false;
    };
}
