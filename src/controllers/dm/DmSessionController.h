/**
 * @file DmSessionController.h
 * @brief Owns DM handshake lifecycle: requests, accept/reject/end.
 * @author SashexSRB
 *
 * Runs the X3DH handshake, carries the request, accept, reject and end
 * messages, and owns the on-disk session store. Message content lives in
 * DmMessageController and view state in DmConversationController.
 *
 * Since protocol 54 (linked devices) a conversation is a set of device
 * sessions: one per device of the person, and one per other device of one's
 * own (for the copies of what one sends). A new conversation asks the
 * person once per device of theirs (device:false); every session after
 * that is a silent device session (device:true), set up when a message is
 * about to go to a device there is none with yet. Which devices there are
 * comes from the signed device list in each bundle (verifyBundle(), then
 * DeviceList::remember()); a device dropped from it loses its session.
 */

#pragma once

#include <QObject>
#include <functional>
#include <QString>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>

#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/dm/DmConversationsModel.h"
#include "src/crypto/DmMessageCrypto.h"
#include "src/controllers/dm/DmGates.h"
#include "src/controllers/dm/DmMessageHooks.h"
#include "src/controllers/dm/DmOutgoingRequests.h"
#include "src/controllers/dm/DmPeerTrust.h"
#include "src/controllers/dm/DmRemoteLookup.h"
#include "src/network/wire/DmWire.h"
#include "src/crypto/DeviceList.h"
#include "src/crypto/DmHandshakeService.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class UiController;
class IDmKeyStore;

/** @brief Drives the DM handshake protocol and session lifecycle. */
class DmSessionController : public QObject, public DmSessionHooks {
    Q_OBJECT
public:
    /**
     * @brief The policy gates (DmGates.h): closed conversations keep a linked server's person's device sessions until a
     *        new accept reopens them; friends are accepted unasked, "Only friends" drops strangers from linked
     *        servers, and friend requests show under Friends.
     */
    void setGates(DmGates gates) { Q_ASSERT(gates.wired()); gates_ = std::move(gates); }

    /** @brief A request from a peer, held until the user answers it. */
    struct PendingIncomingDmRequest {
        QString fromDeviceId;          ///< The device that asked.
        QByteArray ephemeralPublicKey; ///< The initiator's X3DH ephemeral key.
        qint64 spkKeyId = 0;           ///< Which of our signed prekeys they used.
        bool hasOpk = false;           ///< Whether they used a one-time prekey.
        qint64 opkKeyId = 0;           ///< Which one-time prekey, if any.
        bool ephemeral = false;        ///< Whether they asked for no history.
        bool device = false;           ///< A silent device session, not a person's request.
        bool replaces = false;         ///< A device session built while its sender held one with this device.
        bool waitingForUnlock = false; ///< Not asked yet: the app lock was up when it came.
        QJsonObject first;             ///< From a linked server: its first message, opened once the session is complete.
        bool fromHeld = false;         ///< Accepted from a held row: the row stays held until the session is made.
        quint64 mailboxToken = 0;      ///< Keeps its frame from being acknowledged until it is answered.
        bool accepted = false;         ///< The user said yes, and the sender's identity was asked for.
        bool silent = false;           ///< Answered on another own device: completed, or dropped, without a word to the sender.
    };

    /**
     * @brief Builds the controller.
     * @param session The per-login session state.
     * @param messageController Parses server frames and emits application events.
     * @param uiController Manages page switching and the UI models.
     * @param socketManager The connection to the server.
     * @param keyStore Where this account's prekey private keys are read from.
     * @param prompts How the user is asked questions.
     * @param ui Qt Designer UI pointer for direct widget access.
     */
    explicit DmSessionController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        network::SocketManager* socketManager,
        IDmKeyStore*            keyStore,
        ui::IUserPrompts*       prompts,
        Ui::ChatPage*         ui,
        QObject*                parent = nullptr
    );

    // --- Friends ----------------------------------------------------------------------------------------

    /** @brief Drops the request held from @p peerKey without a word to them (Ignore); one's other devices drop theirs. */
    void dropHeldQuietly(const QString& peerKey);

    /** @return Whether a request from @p peerKey is held here (Requests, or a friend request). */
    static bool holdsRequestFrom(const QString& peerKey);

    /** @brief Connects MessageController's and the DM view's session signals. Call once. */
    void connectSignals();

    /**
     * @brief Sets how the peer is told, inside the conversation, that this side is ending it.
     * @param sender Sends the end marker; returns whether it went.
     */
    void setEndMarkerSender(std::function<bool(const QString&)> sender);

    /**
     * @brief Sets how a marker goes to one's own other devices (DmOwnDevices::send).
     * @param sender Sends the marker; returns whether it went.
     */
    void setOwnControlSender(std::function<bool(const QString&)> sender);

    // DmSessionHooks, documented there.
    bool sessionsReady(const QString& peerKey) const override;
    void prepareSessions(const QString& peerKey) override;
    void invalidateSessions(const QString& peerKey) override;
    void resetDeviceSession(const QString& peerKey, const QString& deviceId) override;

    // --- First contact ---

    /** @brief The lookups on linked servers: typed, from contact links, for friend requests. */
    DmRemoteLookup& lookup() { return lookup_; }

    /** @brief The pinned identities, safety numbers and verified state. */
    DmPeerTrust& trust() { return trust_; }

    /** @brief The requests this account sent, until answered. */
    DmOutgoingRequests& outgoing() { return outgoing_; }

    /** @brief Accepts the request held from a person (verified by now, or their contact link opened). */
    void acceptHeld(const QString& peerKey);

    /** @brief Declines the request held from a person, and says so to them and to one's other devices. */
    void declineHeld(const QString& peerKey);

    /** @brief Asks again for the previews of held requests from linked servers not opened yet (once per connection). */
    void retryPreviews();

    /** @brief Accepts a held request from a linked server (its row's Accept). */
    void acceptRemoteHeld(const QString& peerKey) { acceptHeld(peerKey); }

public slots:

    /**
     * @brief Closes a session and tells the peer.
     * @param peerUserId The conversation to end.
     */
    void endDmSession(const QString& peerUserId);

    /**
     * @brief An accept of @p peerUserId's request found no request left (NO_REQUEST, protocol 62): while that accept is in
     *        flight, the conversation it made and any held entry go quietly (no notice, no history line).
     */
    void onRequestGone(const QString& peerUserId);

    /** @brief Scrubs and drops all in-flight handshake state. Call on logout. */
    void clearPendingRequests();

    /**
     * @brief Puts every stored conversation back in the list, once the vault is open.
     *
     * The sessions outlive a restart; without this their rows did not, and a
     * message arriving in one had nowhere to show that it had arrived.
     */
    void restoreConversations();

    /**
     * @brief Closes a session the peer ended.
     * @param fromUserId The peer who ended it.
     */
    void onDmSessionEndedByPeer(const QString& fromUserId);

    /**
     * @brief Another of one's own devices ended the conversation (its own copy of the end marker).
     * @param peerUserId The conversation.
     */
    void onDmSessionEndedByOwnDevice(const QString& peerUserId);

    /**
     * @brief Another of one's own devices answered a person's request (request-answered marker).
     *
     * A request held here is completed silently (accept) or dropped
     * (reject), without a word to the person: they had their answer. One not
     * here yet is answered the same way when it comes.
     *
     * @param peerUserId Who asked.
     * @param accepted Whether it was accepted.
     */
    void onRequestAnsweredElsewhere(const QString& peerUserId, bool accepted);

    /**
     * @brief The server could not deliver a request to a device: it is no longer on that user's list.
     * @param peerKey The user.
     * @param deviceId The device.
     */
    void onDeviceGone(const QString& peerKey, const QString& deviceId);

    /**
     * @brief The server says the peer ended the conversation.
     *
     * Noted, not acted on: the peer's own marker, inside the conversation,
     * is what ends it (see onDmSessionEndedByPeer).
     *
     * @param fromUserId The peer.
     */
    void onDmSessionEndNoticed(const QString& fromUserId);

    /**
     * @brief The home server closed the conversation with a linked server's person: their account is gone
     *        there, or this server's operator blocked them. No word of theirs will come, so this one ends it here:
     *        the device sessions and the agreement go, a held request from them goes without a word, a request out
     *        to them is dropped. The row stays until the next start, its history with the line that closes it
     *        (written by DmEventLog::recordKept() first).
     * @param peerUserId Their store key.
     */
    void closeByServer(const QString& peerUserId);

signals:
    /** @brief A request this account sent was canceled here or on another own device: its sends are forgotten. */
    void requestCanceled(const QString& peerUserId);

    /** @brief A request to a linked server's person went with its first message, or ended: one's other devices are told. */
    void remotePendingChanged(const QString& peer, bool pending);

    /** @brief A lookup opened a conversation with @p peer, named @p name: one's other devices are told the name. */
    void remoteNameLearned(const QString& peer, const QString& name);

    /** @brief A held request from a linked server was accepted: its first message is read now, through the new session. */
    void firstMessageAccepted(const synapsys::controller::dmwire::Incoming& message);

    /** @brief A held request's first message was opened for its preview. */
    void heldPreviewChanged(const QString& peerKey, const QString& preview);

    /** @brief A request was held for verification ("Only accept direct messages from verified contacts"). */
    void requestHeld(const QString& peerKey);

    /**
     * @brief A conversation row should be created or updated.
     * @param peerUserId The conversation's peer.
     * @param displayName The name to show.
     * @param state The session state to show.
     * @param ephemeral Whether the conversation keeps no history.
     */
    void conversationUpsertRequested(const QString& peerUserId, const QString& displayName,
                                      DmConversationsModel::SessionState state, bool ephemeral);

    /**
     * @brief An existing conversation row's session state changed.
     * @param peerUserId The conversation affected.
     * @param state The state to show.
     */
    void conversationSessionStateChanged(const QString& peerUserId, DmConversationsModel::SessionState state);

    /**
     * @brief The conversation should be removed, falling back to a channel.
     * @param peerUserId The conversation to remove.
     */
    void conversationRemoved(const QString& peerUserId);

    /**
     * @brief The conversation should be removed, leaving the view blank.
     *
     * Used only when our own outgoing request is rejected.
     *
     * @param peerUserId The conversation to remove.
     */
    void conversationDismissed(const QString& peerUserId);

    /**
     * @brief Ask the view to switch to this peer's conversation.
     * @param peerUserId The conversation to open.
     */
    void conversationOpenRequested(const QString& peerUserId);

    /**
     * @brief A session is now usable for this peer.
     * @param peerUserId The conversation's peer.
     * @param ephemeral Whether the conversation keeps no history.
     */
    void dmSessionEstablished(const QString& peerUserId, bool ephemeral);

    /**
     * @brief A request this account sent was accepted, and a session with each device asked is kept.
     *
     * The other side holds no chain to send on until something comes from
     * here: an empty control goes to each of those devices at once.
     * @param peerUserId Who accepted.
     */
    void outgoingRequestAccepted(const QString& peerUserId);

    /**
     * @brief A bundle asked for by prepareSessions() was handled: messages to @p peerKey may be sealed.
     * @param peerKey The user (one's own id for one's own devices).
     */
    void deviceSessionsReady(const QString& peerKey);

    /**
     * @brief This device set up a session with at least one device of @p peerKey, as the initiator.
     *
     * Emitted before deviceSessionsReady(). The other side cannot send on its
     * end until it has received something: unless a message follows at once,
     * an empty control is sent (DmMessageController::onSessionsStarted()).
     *
     * @param peerKey The user (one's own id for one's own devices).
     */
    void deviceSessionsStarted(const QString& peerKey);

    /**
     * @brief A bundle asked for by prepareSessions() could not be had or used.
     * @param peerKey The user.
     * @param error Why: a server code, or UNTRUSTED, STALE_LIST.
     */
    void deviceSessionsFailed(const QString& peerKey, const QString& error);

    /**
     * @brief A contact's verified device list changed: a device came or went.
     *
     * Recorded as a line in the conversation (no names, no count).
     *
     * @param peerKey The contact.
     * @param added Whether a device came.
     * @param removed Whether a device went.
     */
    void peerDevicesChanged(const QString& peerKey, bool added, bool removed);

    /** @brief A friend request's sessions are made (DmOutgoingRequests, DmRemoteLookup::findForFriend()): it may go first. */
    void friendFirstReady(const QString& peer);

    /** @brief A friend request's sessions could not be made: @p error is the server's word or a client one. */
    void friendFirstFailed(const QString& peer, const QString& error);

    /** @brief A held request's first message is a friend request: it belongs under Friends › Pending. */
    void friendRequestHeld(const QString& peer, qint64 atMs);

    /** @brief A request held here went without an answer (its sender canceled it, or it was dropped). */
    void heldRequestGone(const QString& peer);

private slots:
    /**
     * @brief Verifies a fetched bundle, then asks a person or sets up device sessions.
     * @param bundle The bundle, shapes checked.
     */
    void onPrekeyBundleReceived(const synapsys::controller::dmwire::Bundle& bundle);

    /**
     * @brief Reports a bundle the server would not supply.
     * @param peerKey The user it was asked for.
     * @param error Why it was refused.
     */
    void onPrekeyBundleFailed(const QString& peerKey, const QString& error);

    /**
     * @brief Completes a silent device session, or holds a person's request and asks the user about it.
     * @param request The request.
     */
    void onDmRequestReceived(const synapsys::controller::dmwire::Request& request);

    /**
     * @brief Checks a peer's identity keys before completing a handshake.
     * @param peerKey The identity's owner.
     * @param dhPublicKey Their X25519 identity key.
     * @param signPublicKey Their Ed25519 identity key.
     * @param timestampMs When the server assembled the response.
     * @param serverSignature The server's signature over it.
     * @param log Its proof in the key log; missing or bad, refused as a bad signature is.
     */
    void onDmIdentityReceived(const QString& peerKey, const QByteArray& dhPublicKey,
                               const QByteArray& signPublicKey, qint64 timestampMs,
                               const QByteArray& serverSignature, const QJsonObject& log);

    /**
     * @brief Reports an identity the server would not supply.
     * @param peerKey The user it was asked for.
     * @param error Why it was refused.
     */
    void onDmIdentityFailed(const QString& peerKey, const QString& error);

    /**
     * @brief A device-list frame: the LIST_CHANGED push, or the answer to a list fetch.
     * @param magic Which.
     * @param obj Its payload.
     */
    void onDeviceFrame(quint32 magic, const QJsonObject& obj);

private:
    /**
     * @brief Asks the user about a held request, once the app lock is not up.
     *
     * A question put while the lock covers the window is closed by it, and a
     * closed question is not a "no": the request stays held and is asked
     * again when the lock closes, never answered for the user.
     *
     * @param fromUserId Who sent it.
     * @param ephemeralPublicKey Which of their requests this is; a newer one takes its place.
     * @param accountId The account it came to.
     */
    void askAboutRequest(const QString& fromUserId, const QByteArray& ephemeralPublicKey, const QString& accountId);

    /**
     * @brief Ends a held request without an answer being sent for it, or after one was, and lets its frame go.
     * @param peerKey The sender.
     */
    void finishRequest(const QString& peerKey);

    /** @brief Notes a request as dealt with, so the same one sent again is not asked about. */
    void rememberAnswered(const QByteArray& ephemeralPublicKey);

    /**
     * @brief Runs the responder's half of one device's request and stores the session.
     * @param peerKey The requester (oneself for an own device).
     * @param request Its fields.
     * @param dhPublicKey The requester's X25519 identity key, verified or pinned.
     * @param answerKeys Whether a request this device can never answer is refused with KEYS (said to its sender).
     * @return Whether the session is stored.
     */
    bool completeRequest(const QString& peerKey, const PendingIncomingDmRequest& request,
                         const QByteArray& dhPublicKey, bool answerKeys);

    /** @brief Completes the silent device requests parked until @p peerKey's identity was known. */
    void completeParked(const QString& peerKey, const QByteArray& dhPublicKey);

    /**
     * @brief A verified bundle's devices: sessions for those without one, none for those gone.
     * @param peerKey Whose.
     * @param dhPublicKey Their identity key.
     * @param verified The verified list and parts.
     * @return How many sessions were set up.
     */
    int setUpDeviceSessions(const QString& peerKey, const QByteArray& dhPublicKey,
                            const network::DmHandshakeService::VerifiedBundle& verified);

    /**
     * @brief Keeps a verified list, and drops the sessions of devices no longer on it.
     * @return The update; refused (Stale, Conflict) when the server handed out an older list.
     */
    network::DeviceList::Update keepList(const QString& peerKey, const network::DeviceList& list);

    /** @return One's own user id, as a decimal. */
    QString ownUserId() const;

    /** @brief Checks a bundle's server signature and its key-log proof under @p serverKey; throws when either fails. */
    static network::DmHandshakeService::VerifiedBundle verifyLogged(const dmwire::Bundle& bundle, const QByteArray& serverKey);

    /**
     * @brief A party on this server, as the safety number names them.
     * @param peerKey Their id here, as it arrived.
     */
    crypto::DmAddress here(const QString& peerKey) const;

    /** @brief A peer's store key as crypto names them: their server's key and their userId there (PeerRef.h). */
    crypto::DmAddress addressOf(const QString& peerKey) const;

    /** @brief This account, as the safety number names it. */
    crypto::DmAddress self() const;

    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief Parses server frames and emits application events. */
    MessageController*      messageController_;

    /** @brief Manages page switching and the UI models. */
    UiController*           uiController_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief Where this account's prekey private keys are read from. */
    IDmKeyStore*            keyStore_;

    /** @brief How the user is asked questions. */
    ui::IUserPrompts*       prompts_;

    /** @brief Qt Designer UI pointer for direct widget access. */
    Ui::ChatPage*         ui_;

    /** @brief Requests from peers, awaiting the user's answer. */
    QHash<QString, PendingIncomingDmRequest> pendingIncomingDmRequests_;

    /** @brief Ephemeral keys of requests dealt with lately, newest last. */
    QList<QByteArray> answeredOrder_;
    QSet<QByteArray> answeredRequests_;

    /** @brief Sends the end marker inside the conversation; set by the app controller. */
    std::function<bool(const QString&)> endMarkerSender_;

    /** @brief Sends a marker to one's own other devices; set by the app controller. */
    std::function<bool(const QString&)> ownControlSender_;

    /** @brief Answers other own devices gave to requests not here yet: by person, with when. */
    struct SiblingAnswer {
        bool accepted = false;
        qint64 atMs = 0;
    };
    QHash<QString, SiblingAnswer> siblingAnswers_;

    /** @brief How long a sibling's answer waits for its request, in milliseconds. */
    static constexpr qint64 kSiblingAnswerMs = 10 * 60 * 1000;

    /** @brief How long a person's request waits before it is asked, so a sibling's answer can come first. */
    static constexpr int kAskDelayMs = 1500;

    /** @brief Silent device requests from people whose identity is being fetched, by person. */
    QHash<QString, QList<PendingIncomingDmRequest>> parkedDeviceRequests_;

    /** @brief Linked servers' people's device-session requests kept until their accept (deviceRequestStep() Park). */
    QHash<QString, QList<dmwire::Request>> devicesBeforeAccept_;

    /** @brief See setGates(). */
    DmGates gates_;

    /** @brief Held requests not shown yet: their preview says whether they are friend requests (settleHidden()). */
    QSet<QString> hiddenHeld_;

    /** @brief Whether @p peerKey is a friend, and a request of theirs is accepted unasked. */
    bool isFriend(const QString& peerKey) const { return gates_.friendOf(peerKey); }

    /** @brief After a decline: the row goes, or is Active again while a conversation is here (plexuspeople::afterDecline). */
    void afterDecline(const QString& peerKey);

    /** @brief Completes the device sessions kept for @p peer until their accept. */
    void takeParkedDevices(const QString& peer);

    /** @brief Users whose bundle prepareSessions() asked for and has not had. */
    QSet<QString> bundleWanted_;

    /** @brief Users whose devices are known to have changed since their sessions were set up. */
    QSet<QString> stale_;

    /** @brief Per user, the list version a bundle was handled at this login. */
    QHash<QString, quint32> handledAt_;

    /** @brief Users whose list was asked for and has not come. */
    QSet<QString> listWanted_;

    /** @brief Devices that set up a session before their list said they were there, by user. */
    QHash<QString, QSet<QString>> unlistedSessions_;

    /**
     * @brief Devices whose session this device dropped to set it up again, as "user/device".
     *
     * Their next request says it replaces a session. Kept for this login only.
     */
    QSet<QString> replacing_;

    /** @brief Holds a pending request for verification, in place of asking; its frame is let go. */
    void holdRequest(const QString& fromUserId);

    /** @brief Holds a person's request from a linked server: never asked about, kept with its first message. */
    void holdRemoteRequest(const dmwire::Request& r);

    /** @brief An accept from a held row did not go through: the row stays held, marked for a retry. */
    void heldAcceptFailed(const QString& peerKey);

    /** @brief Opens a held request's first message with this device's signed prekey alone, for its preview. */
    void previewHeld(const QString& peerKey, const QByteArray& dhPublicKey);

    /** @brief After a preview: a friend request goes under Friends; anything else held hidden is shown, or dropped. */
    void settleHidden(const QString& peerKey, bool friendRequest);

    /** @brief Says no to a pending request of @p fromUserId: forgotten here, refused to them, told to this account's devices. */
    void rejectRequest(const QString& fromUserId);

    /** @brief Accepts this device sent, by person, with when (protocol 62: a NO_REQUEST answer acts only on these). */
    QHash<QString, qint64> acceptsSent_;

    /** @brief Held requests from linked servers whose sender's identity was asked for, for the preview. */
    QSet<QString> previewWanted_;

    /** @brief Previews asked on this connection: once per row per connection. */
    QSet<QString> previewAsked_;

    friend class DmRemoteLookup;
    friend class DmPeerTrust;
    friend class DmOutgoingRequests;
    DmRemoteLookup lookup_{ *this };
    DmPeerTrust trust_{ *this };
    DmOutgoingRequests outgoing_{ *this };
};

} // namespace synapsys::controller