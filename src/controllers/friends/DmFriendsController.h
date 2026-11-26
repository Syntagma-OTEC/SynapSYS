/**
 * @file DmFriendsController.h
 * @brief FriendsController over the DM path (Phase 17h): the record kept sealed on the device and in the sync log,
 *        friend requests and answers as sealed DM markers, presence for friends on other servers.
 * @author SashexSRB
 *
 * - Add friend: someone here with no conversation gets a DM request carrying the friend request as its first message
 *   (DmSessionController::startFriendRequest()); a linked server's person is looked up quietly and gets the same
 *   (lookupRemoteForFriend()); anyone with a conversation gets the friend request inside it. No row and nothing opened
 *   while it waits: it shows under Friends › Pending.
 * - A friend request held under the gate is shown under Friends › Pending, never under Requests; Accept accepts the
 *   held request (the conversation) and answers inside it once it is made. Ignore drops it without a word.
 * - A friend's new conversation is accepted unasked; "Only friends" drops the rest of what linked servers' people send.
 * - The record (FriendsStore.h) is sealed in friends_<account>.json and goes to the sync log as friends:list, merged
 *   per person: the later change wins.
 * - Presence for friends on other servers who share it (PresenceBook); this account's own sent as sealed presence
 *   markers to the friends it shares with, on change, every 10 minutes, offline on a clean quit. Paced (PresencePacer:
 *   at most 10 per 10 s per device, behind this device's other DMs) and refreshed by one device of the account's, the
 *   most present (OwnDevices, learned from the other devices' copies).
 */

#pragma once

#include "src/controllers/friends/FriendsController.h"
#include "src/store/FriendsStore.h"

#include <QHash>
#include <QJsonValue>
#include <QPointer>
#include <QSet>

#include <functional>

class QTimer;
class UsersTreeModel;

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class DmSessionController;
    class DmMessageController;

    /**
     * @class DmFriendsController
     * @brief The concrete FriendsController.
     */
    class DmFriendsController : public FriendsController {
        Q_OBJECT
    public:
        DmFriendsController(session::ClientSession* session, DmSessionController* sessions, DmMessageController* messages,
                            UsersTreeModel* members, QObject* parent = nullptr);
        ~DmFriendsController() override;

        // --- Wiring (the composition root) -------------------------------------------------------------------------

        /** @brief Blocks a person by store key (BlockController::requestChangeKey(), which asks first). */
        void setBlocker(std::function<void(const QString& peerKey)> block) { block_ = std::move(block); }

        /** @brief The hubs this account shares with a member, by name (HubController's members lists). */
        void setHubSource(std::function<QStringList(const QString& fp, const QString& userId)> hubs) { hubs_ = std::move(hubs); }

        /** @brief This server's pinned identity key, for a contact link's server part. */
        void setHomeKeySource(std::function<QByteArray()> homeKey) { homeKey_ = std::move(homeKey); }

        /** @brief Connects the DM controllers' and the stores' signals. Call once. */
        void connectSignals();

        /** @brief Opens the account's record (its vault is open). */
        void open();

        /** @return The file @p accountId's friends record is sealed in. */
        static QString pathFor(const QString& accountId);

        /** @brief Forgets everything in memory (sign-out); offline goes to those this account shared with first. */
        void close();

        /** @brief Sends offline to the friends this account shares its status with (a clean quit, a sign-out). */
        void sendOffline();

        /** @brief A linked server's person's account is gone there (END forgotten): they show Account gone. */
        void noteGone(const QString& peerKey);

        // --- The sync log (friends:list) ---------------------------------------------------------------------------

        /** @return The record as the sync log carries it; empty before open(). */
        QJsonObject record() const;

        /** @brief Merges a record another device wrote. @return Whether it was taken. */
        bool applyRecord(const QJsonValue& value);

        /** @return The store, for tests. */
        const friends::FriendsStore& store() const { return store_; }

        // --- FriendsController -------------------------------------------------------------------------------------

        QVector<Friend> friends() const override;
        QVector<Pending> pending() const override;
        std::optional<Friend> friendOf(const QString& fp, const QString& userId) const override;
        int onlineCount() const override;
        QStringList sharedHubs(const QString& fp, const QString& userId) const override;
        void addFriend(const QString& who) override;
        void accept(const QString& fp, const QString& userId) override;
        void ignore(const QString& fp, const QString& userId) override;
        void cancelRequest(const QString& fp, const QString& userId) override;
        void remove(const QString& fp, const QString& userId) override;
        void block(const QString& fp, const QString& userId) override;
        void setNickname(const QString& fp, const QString& userId, const QString& nickname) override;
        void setShareMyStatus(const QString& fp, const QString& userId, bool share) override;
        void openConversation(const QString& fp, const QString& userId) override;
        void compareSafetyWords(const QString& fp, const QString& userId) override;
        bool friendsReach(const QString& fp) const override;
        bool onlyFriends() const override { return store_.onlyFriends(); }
        void setOnlyFriends(bool on) override;
        QString keyOfPeer(const QString& peerKey) const override;

        /** @return Whether the DM store key @p peerKey is a friend now (the gate's test). */
        bool isFriendPeer(const QString& peerKey) const;

        /** @return Whether a request from @p peerKey is a friend request held for an answer. */
        bool isIncomingPeer(const QString& peerKey) const;

    signals:
        /** @brief The record changed here (the sync log writes it). */
        void recordChanged();

    private:
        /** @brief A person by both names: the friend key's parts and the DM store key. */
        struct Who {
            QString fp;
            QString userId;
            QString peer;       ///< Empty when their server is not known here.
            QString username;
            QString alias;
        };

        /** @return The person behind a DM store key; nothing when it is no key or their server is not known. */
        std::optional<Who> whoOfPeer(const QString& peerKey) const;

        /** @return The DM store key of a friend key's parts; empty when their server is not known. */
        QString peerOf(const QString& fp, const QString& userId) const;

        /** @brief After a change: saved, told to the sync log and the UI. */
        void changedHere();

        /** @brief Tells the UI soon (coalesced: roster and presence changes come in bursts). */
        void changedSoon();

        void save() const;

        /** @brief Sends a friend marker; false when it could not be sealed. */
        bool sendMarker(const QString& peer, bool accept);

        /** @brief A friend request or answer came in a conversation, or as a request's first message once accepted. */
        void onFriendMarker(const QString& peer, bool accept, qint64 sentAtMs);

        /** @brief A held request's first message is a friend request. */
        void onFriendRequestHeld(const QString& peer, qint64 atMs);

        /** @brief A held request went without an answer. */
        void onHeldGone(const QString& peer);

        /** @brief A friend's presence came. */
        void onPresence(const QString& peer, const QString& deviceId, const QString& state, qint64 untilMs);

        /** @brief This account's shown presence changed (or, @p force, the refresh is due): those it shares with are queued. */
        void onOwnPresence(bool force);

        /** @brief Sends what the pacer allows now, and wakes when it allows more. */
        void pumpPresence();

        /** @brief This device's last word to @p peer becomes offline (sharing stopped, removed); nothing to a blocked one. */
        void stopSharingWith(const QString& peer);

        /** @brief Another own device's presence copy came: which device refreshes may change. */
        void onOwnPresenceSeen(const QString& deviceId, const QString& state, qint64 untilMs);

        /** @brief Decides again whether this device refreshes; refreshes at once when it just became the one. */
        void reElect();

        /** @return This account's state as it crosses: online, away, offline. */
        QString ownState() const;

        /** @brief Sends this account's state to one friend it shares with (a conversation is needed). */
        void sendPresenceTo(const QString& peer, const QString& state);

        /** @brief Reports an addFriend() outcome once. */
        void finishAdd(const QString& peerOrAddress, const QString& error);

        /** @brief A person here, by username (case aside); empty when nobody here has it. */
        QString localIdOf(const QString& username) const;

        /** @brief Starts a request to someone here / on a linked server once the address is read. */
        void addLocal(const QString& who, const QString& username, const QByteArray& linkIdentityFp);
        void addRemote(const QString& who, const QString& username, const QString& alias, const QByteArray& linkIdentityFp);

        /** @brief A friend request's sessions are ready, or the person was found: check a link's keys, then send. */
        void sendRequestTo(const QString& peer);

        /** @return Shown presence of a friend (this server: the roster; another: PresenceBook). */
        Presence presenceOf(const friends::Entry& e) const;

        /** @return Reach of a listed person. */
        Reach reachOf(const friends::Entry& e) const;

        /** @return An entry as the UI's Friend; @p talking, when given, the conversations here (listed once per list). */
        Friend toFriend(const friends::Entry& e, const QSet<QString>* talking = nullptr) const;

        static qint64 nowMs();

        session::ClientSession* session_;
        QPointer<DmSessionController> sessions_;
        QPointer<DmMessageController> messages_;
        QPointer<UsersTreeModel> members_;
        std::function<void(const QString&)> block_;
        std::function<QStringList(const QString&, const QString&)> hubs_;
        std::function<QByteArray()> homeKey_;

        friends::FriendsStore store_;
        friends::PresenceBook presence_;
        QString account_;                    ///< Whose record is open; empty before open().

        /** @brief addFriend() calls waiting for an outcome: by DM store key, or by "tag/name" for a remote lookup. */
        QHash<QString, QString> adds_;

        /** @brief A contact link's identity fingerprint, by the same keys as adds_: checked once the keys are known. */
        QHash<QString, QByteArray> linkPins_;

        QSet<QString> gone_;                 ///< Linked servers' people whose account is gone there.
        QSet<QString> verified_;             ///< DM store keys whose pinned keys are verified here (safety words compared).
        QHash<QString, QString> sentState_;  ///< DM store key -> the last state sent to them.
        friends::PresencePacer pacer_;       ///< Presence waiting to go, paced.
        friends::OwnDevices ownDevices_;     ///< This account's other devices' presence, from their copies.
        bool refresher_ = true;              ///< This device sends the 10-minute refreshes.
        QTimer* refresh_ = nullptr;          ///< Every PresenceBook::kRefreshMs while online or away.
        QTimer* soon_ = nullptr;             ///< Coalesces changed().
        QTimer* roster_ = nullptr;           ///< Coalesces roster changes into changedSoon().
        QTimer* expiry_ = nullptr;           ///< Fires when a presence runs out.
        QTimer* pace_ = nullptr;             ///< Fires when the pacer allows the next presence.
        QTimer* ownExpiry_ = nullptr;        ///< Fires when another own device's presence runs out.
    };

}
