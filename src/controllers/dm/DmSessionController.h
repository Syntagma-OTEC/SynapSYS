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
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/utils/DmMessageCrypto.h"
#include "src/controllers/dm/DmWire.h"
#include "src/network/DeviceList.h"
#include "src/network/DmHandshakeService.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

class MessageController;
class UiController;
class IDmKeyStore;

/**
 * @class DmSessionController
 * @brief Drives the DM handshake protocol and session lifecycle.
 */
class DmSessionController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Which conversations the home server closed (17g-3, DmConversationController::isClosed()): a linked
     *        server's person's device sessions are kept for those until a new accept reopens them.
     */
    void setClosedTest(std::function<bool(const QString&)> closed) { closedTest_ = std::move(closed); }

    /**
     * @struct PendingIncomingDmRequest
     * @brief A request from a peer, held until the user answers it.
     */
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
     * @struct PendingOutgoingDmRequest
     * @brief A request we sent, held until the peer accepts it.
     */
    struct PendingOutgoingDmRequest {
        /** @brief What one device's request holds until the person accepts. */
        struct Part {
            QByteArray sessionKey; ///< Already computed; held until the accept confirms.

            /**
             * @brief The device's signed prekey, kept for the ratchet's first step.
             *
             * The initiator's first message has to be addressed to a ratchet key of
             * theirs, and this is the only one it can know before they reply. Held
             * because the bundle is gone by the time the accept arrives.
             */
            QByteArray peerSpkPublicKey;
        };

        QHash<QString, Part> parts; ///< One per device of the person that was asked, by device id.
        bool ephemeral = false;     ///< Whether we asked for no history.

        /** @brief What a request to a device on a linked server sends with the first message (17g-2). */
        struct RemotePart {
            QByteArray ephemeralPublicKey;
            qint64 spkKeyId = 0;
            bool hasOpk = false;
            qint64 opkKeyId = 0;
        };

        bool remote = false;                    ///< To someone on a linked server: the ratchets are stored at once.
        bool firstSent = false;                 ///< Its requests went, with the first message.
        QHash<QString, RemotePart> remoteParts; ///< By device id, until the first message goes.
        bool quiet = false;                     ///< A friend request's (17h): no row while it waits.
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
     * @param parent Qt parent object.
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

    // --- Friends (17h) ----------------------------------------------------------------------------------------

    /** @brief Whether someone is a friend (FriendsController): their new conversation is accepted unasked, past the gate. */
    void setFriendTest(std::function<bool(const QString&)> isFriend) { friendTest_ = std::move(isFriend); }

    /**
     * @brief Whether "Only friends" holds (FriendsController): a request from a linked server's person that is neither a
     *        friend request nor from a friend is dropped without a word (as a declined one from there is).
     */
    void setOnlyFriendsTest(std::function<bool()> onlyFriends) { onlyFriendsTest_ = std::move(onlyFriends); }

    /** @brief Whether a held request is a friend request shown under Friends, not under Requests (no row of its own). */
    void setFriendRequestTest(std::function<bool(const QString&)> isRequest) { friendRequestTest_ = std::move(isRequest); }

    /**
     * @brief A friend request to someone on this server with no conversation (17h): their bundle is fetched, a session per
     *        device of theirs made at once (no one-time prekeys, so their devices can read it before accepting), and
     *        friendFirstReady() says the friend request may go as the request's first message. No row, nothing opened.
     * @param linkFp A contact link's identity fingerprint: keys that are not its are refused before anything is pinned
     *        (friendFirstFailed() with KEY_MISMATCH).
     */
    void startFriendRequest(const QString& userId, const QByteArray& linkFp = QByteArray());

    /**
     * @brief A friend request to a linked server's person (17h): looked up quietly; friendLookupDone() says how it went.
     * @param linkFp As for startFriendRequest(): keys that are not the link's end it with kFriendKeyMismatch, nothing pinned.
     */
    void lookupRemoteForFriend(const QString& name, const QString& alias, const QByteArray& linkFp = QByteArray());

    /** @brief friendLookupDone()'s status when the keys found are not the contact link's (nothing pinned, nothing set up). */
    static constexpr int kFriendKeyMismatch = -1;

    /**
     * @return Whether a conversation with @p peer is agreed here: one exists and no request of this account's to them is
     *         still out (a friend request's sessions are made before the other side answers, 17h).
     */
    bool conversationAgreed(const QString& peer);

    /** @return Whether the request out to @p peer is a friend request's, waiting without a row (17h). */
    bool quietRequestTo(const QString& peer);

    /** @brief Drops the request held from @p userId without a word to them (Ignore); one's other devices drop theirs. */
    void dropHeldQuietly(const QString& userId);

    /** @return Whether a request from @p userId is held here (Requests, or a friend request). */
    static bool holdsRequestFrom(const QString& userId);

    /** @brief Connects MessageController's and the DM view's session signals. Call once. */
    void connectSignals();


    /**
     * @brief Sets how the peer is told, inside the conversation, that this side is ending it.
     * @param sender Sends the end marker; returns whether it went.
     */
    void setEndMarkerSender(std::function<bool(const QString&)> sender);

    /**
     * @brief Sets how a marker goes to one's own other devices (DmMessageController::sendOwnControl).
     * @param sender Sends the marker; returns whether it went.
     */
    void setOwnControlSender(std::function<bool(const QString&)> sender);

    /**
     * @brief Whether a message to @p userId can be sealed now: the sessions with their devices are known.
     *
     * True once a bundle was handled at the list version held, or, after a
     * restart, when sessions are held with devices on the list kept. False
     * while a bundle is on its way or the devices are known to have changed.
     * For one's own user id: one's other devices, and true when there are none.
     */
    bool sessionsReady(const QString& userId) const;

    /**
     * @brief Fetches @p userId's bundle and sets up a session with each of their devices that has none.
     *
     * deviceSessionsReady() or deviceSessionsFailed() follows. Once at a time per user.
     */
    void prepareSessions(const QString& userId);

    /**
     * @brief Takes what is held about @p userId's devices as out of date: the next send fetches their bundle.
     */
    void invalidateSessions(const QString& userId);

    /**
     * @brief Drops the session with one device that keeps failing, and sets it up again.
     *
     * The new request says it replaces a session (see SocketManager::sendDmRequest()),
     * so the device takes it over even if it holds an unanswered setup of its own.
     *
     * @param userId The user (one's own id for one's own devices).
     * @param deviceId The device.
     */
    void resetDeviceSession(const QString& userId, const QString& deviceId);

    // --- First contact (17b-1) ---

    /** @return The safety number of the conversation with a pinned peer; empty when none is pinned. */
    QString safetyNumberFor(const QString& userId) const;

    /** @return The safety number with a peer whose keys are given, pinned or not (a held request's). */
    QString safetyNumberWith(const QString& userId, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) const;

    /**
     * @brief Marks the pinned identity of a peer verified, or not, and says so to the list and the sync log.
     * @param by How: "words", "call" or "link".
     * @return Whether it was written.
     */
    bool markVerified(const QString& userId, bool verified, const QString& by = QString());

    /**
     * @brief Pins keys a human checked (a contact link, matching words), marked verified, without asking.
     *
     * Words: in place of whatever was pinned, since what was compared is the key shown now. A link
     * ("link") never replaces a pinned key (false), and leaves one verified already as it is (true).
     *
     * @return Whether they are pinned and verified.
     */
    bool pinVerified(const QString& userId, const QByteArray& dhPublicKey, const QByteArray& signPublicKey, const QString& by);

    /**
     * @brief Fetches a person's identity for a first-contact check; answered by identityFetched() or identityFetchFailed().
     *
     * The server's signature is checked here, as for every identity answer.
     */
    void fetchIdentity(const QString& userId);

    /** @brief Accepts the request held from a person (verified by now, or their contact link opened). */
    void acceptHeld(const QString& userId);

    /** @brief Declines the request held from a person, and says so to them and to one's other devices. */
    void declineHeld(const QString& userId);

    /** @brief Opens the safety words of a conversation (17b): the header, the banner, the list's menu. */
    void openSafetyWords(const QString& userId) { showSafetyNumber(userId); }

    /**
     * @brief Looks someone up on a linked server (17g-2): "name@alias" typed in the quick switcher.
     *
     * Found, the conversation opens and waits for its first message, which goes with the request. Not
     * found, nothing is sent and the request is shown as sent (remoteLookupDone NotFound): the client never
     * tells which. Any other answer is said with remoteLookupDone.
     */
    void lookupRemote(const QString& name, const QString& alias);

    /**
     * @brief Looks up a contact link's person on a linked server (17g-3b): nothing is set up, pinned or sent; the
     *        answer is checked under that server's key against the link's identity fingerprint and said with
     *        remoteLinkChecked(). A Match keeps the keys for openFromLink().
     * @param name The link's username.
     * @param alias The alias here of the server its server part names (never the link's label).
     * @param identityFp What the link pins, 16 bytes.
     * @param serverFp The link's server part, 16 bytes: the answer must come from, and be signed by, that server.
     */
    void lookupRemoteForLink(const QString& name, const QString& alias, const QByteArray& identityFp, const QByteArray& serverFp);

    /**
     * @brief Opens the conversation a contact link's Match was for, as a found lookup opens one (pinned already).
     * @return false when nothing was kept for @p peer (asked again, or reset meanwhile).
     */
    bool openFromLink(const QString& peer);

    /** @return Whether a request to @p peer on a linked server waits for its first message. */
    bool awaitingFirst(const QString& peer);

    /**
     * @return Whether a request to @p peer on a linked server went with its first message and is not answered yet
     *         ("Request sent"); for an address nobody was found at, always once its first message was written.
     */
    bool requestOutstanding(const QString& peer);

    /**
     * @brief Keeps the first message to an address nobody was found at (17g-2b): it never leaves this device, and
     *        the conversation shows "Request sent" as a found one does.
     * @return Whether one was waiting for it.
     */
    bool keepFirstHere(const QString& peer);

    /**
     * @brief Makes a request whose first message was not sent (refused or expired) wait for it again, with the
     *        same device requests (17g-2b, Retry).
     * @return Whether it does now (false: none went, it was answered, or its sessions are gone).
     */
    bool reopenFirst(const QString& peer);

    /**
     * @brief Another device of one's own sent a request to a linked server's person (@p pending), or it ended there
     *        (17g-2b): this device shows the same outstanding request, "Request sent", until the accept that reaches
     *        every own device (found) — or for good (an address nobody was found at).
     */
    void takeRemotePendingElsewhere(const QString& peer, bool pending);

    /**
     * @brief Sends the requests to someone on a linked server, carrying their first message (17g-2).
     * @param peer Their store key.
     * @param first dmwire::firstMessage() of it, their devices' keys only.
     * @return Whether the requests went (false: none waited for it).
     */
    bool sendRemoteFirst(const QString& peer, const QJsonObject& first);

    /** @brief Asks again for the previews of held requests from linked servers not opened yet (once per connection). */
    void retryPreviews();

    /** @brief Accepts a held request from a linked server (its row's Accept). */
    void acceptRemoteHeld(const QString& userId) { acceptHeld(userId); }

public slots:
    /**
     * @brief Entry point from the users list "Send Direct Message" action.
     *
     * Opens the existing conversation if there is one, otherwise starts a request.
     *
     * @param userId The peer to message.
     * @param username Their display name, as the users list had it.
     */
    void requestStartDm(const QString& userId, const QString& username);

    /**
     * @brief Fetches the peer's bundle and sends a DM request.
     * @param targetUserId The peer to message.
     * @param ephemeral true to ask for a conversation that keeps no history.
     */
    void startDmRequest(const QString& targetUserId, bool ephemeral);

    /**
     * @brief Closes a session and tells the peer.
     * @param peerUserId The conversation to end.
     */
    void endDmSession(const QString& peerUserId);

    /**
     * @brief Cancels a request this account sent (17g-3b), once the user says so ("Cancel request?").
     *
     * The server is told when anything reached it (cancelSendsEnd()); the pending request, its kept keys and first
     * message, the conversation's stores and the sends followed to them go; the row goes; one's other devices are told
     * by a sealed "request-canceled:" marker.
     */
    void askCancelRequest(const QString& peerUserId);

    /**
     * @brief An accept of @p peerUserId's request found no request left (NO_REQUEST, protocol 62): while that accept is in
     *        flight, the conversation it made and any held entry go quietly (no notice, no history line).
     */
    void onRequestGone(const QString& peerUserId);

    /** @brief The same without the question (the harness, and askCancelRequest() once answered). */
    void cancelRequest(const QString& peerUserId);

    /** @return Whether a request this account sent to @p peerUserId is still out here (not accepted, not canceled). */
    bool outgoingRequestHere(const QString& peerUserId);

    /** @brief Another own device canceled its request to @p peerUserId ("request-canceled:"): dropped here, nothing sent. */
    void takeCanceledElsewhere(const QString& peerUserId) {
        if (outgoingRequestHere(peerUserId)) dropOutgoingRequest(peerUserId);
    }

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
     * @param userId The user.
     * @param deviceId The device.
     */
    void onDeviceGone(const QString& userId, const QString& deviceId);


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
     * @brief The home server closed the conversation with a linked server's person (17g-3): their account is gone
     *        there, or this server's operator blocked them. No word of theirs will come, so this one ends it here:
     *        the device sessions and the agreement go, a held request from them goes without a word, a request out
     *        to them is dropped. The row stays until the next start, its history with the line that closes it
     *        (written by DmMessageController::recordClosedByServer() first).
     * @param peerUserId Their store key.
     */
    void closeByServer(const QString& peerUserId);

    /** @brief MAGIC_PLEXUS_DM_LOOKUP_RESPONSE, as MessageController::plexusLookupAnswered() hands it on. */
    void onPlexusLookupAnswered(const QJsonObject& obj);

signals:
    /**
     * @brief A lookup on a linked server is answered, or could not be asked (17g-2).
     * @param address "name@alias" as typed.
     * @param status How it went; Found opens the conversation besides.
     */
    void remoteLookupDone(const QString& address, synapsys::controller::dmwire::Lookup::Status status);

    /**
     * @brief A contact link's lookup on a linked server came back (17g-3b).
     * @param name The username asked for.
     * @param alias The server's alias here.
     * @param outcome A network::contact::RemoteLinkOutcome.
     * @param peer Their store key (Match and KeyMismatch); empty otherwise.
     * @param dhPublicKey Their X25519 key as their server signed it (Match); empty otherwise.
     * @param signPublicKey Their Ed25519 key likewise.
     */
    void remoteLinkChecked(const QString& name, const QString& alias, int outcome, const QString& peer,
                           const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

    /** @brief A request this account sent was canceled here or on another own device (17g-3b): its sends are forgotten. */
    void requestCanceled(const QString& peerUserId);

    /** @brief A request to a linked server's person went with its first message, or ended (17g-2b): one's other devices are told. */
    void remotePendingChanged(const QString& peer, bool pending);

    /** @brief A lookup opened a conversation with @p peer, named @p name (17g-2b): one's other devices are told the name. */
    void remoteNameLearned(const QString& peer, const QString& name);

    /** @brief A held request from a linked server was accepted: its first message is read now, through the new session. */
    void firstMessageAccepted(const synapsys::controller::dmwire::Incoming& message);

    /** @brief A held request's first message was opened for its preview (17g-2). */
    void heldPreviewChanged(const QString& userId, const QString& preview);

    /**
     * @brief A conversation's verified state changed.
     * @param peerUserId The conversation affected.
     * @param verified Whether the safety number was confirmed.
     */
    void conversationVerifiedChanged(const QString& peerUserId, bool verified);

    /** @brief The identity asked for by fetchIdentity() came, signed by the server (17b). */
    void identityFetched(const QString& userId, const QByteArray& dhPublicKey, const QByteArray& signPublicKey);

    /** @brief The identity asked for by fetchIdentity() did not come, or was not signed by the server. */
    void identityFetchFailed(const QString& userId);

    /** @brief A request was held for verification ("Only accept direct messages from verified contacts"). */
    void requestHeld(const QString& userId);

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
     * @brief A request this account sent was accepted, and a session with each device asked is kept (17d-3, E2).
     *
     * The other side holds no chain to send on until something comes from
     * here: an empty control goes to each of those devices at once.
     * @param peerUserId Who accepted.
     */
    void outgoingRequestAccepted(const QString& peerUserId);

    /**
     * @brief A bundle asked for by prepareSessions() was handled: messages to @p userId may be sealed.
     * @param userId The user (one's own id for one's own devices).
     */
    void deviceSessionsReady(const QString& userId);

    /**
     * @brief This device set up a session with at least one device of @p userId, as the initiator.
     *
     * Emitted before deviceSessionsReady(). The other side cannot send on its
     * end until it has received something: unless a message follows at once,
     * an empty control is sent (DmMessageController::onSessionsStarted()).
     *
     * @param userId The user (one's own id for one's own devices).
     */
    void deviceSessionsStarted(const QString& userId);

    /**
     * @brief A bundle asked for by prepareSessions() could not be had or used.
     * @param userId The user.
     * @param error Why: a server code, or UNTRUSTED, STALE_LIST.
     */
    void deviceSessionsFailed(const QString& userId, const QString& error);

    /**
     * @brief A contact's verified device list changed: a device came or went.
     *
     * Recorded as a line in the conversation (no names, no count).
     *
     * @param userId The contact.
     * @param added Whether a device came.
     * @param removed Whether a device went.
     */
    void peerDevicesChanged(const QString& userId, bool added, bool removed);

    /** @brief startFriendRequest() / lookupRemoteForFriend() set up the sessions: the friend request may go first (17h). */
    void friendFirstReady(const QString& peer);

    /** @brief startFriendRequest() could not set anything up: @p error is the server's word or a client one (17h). */
    void friendFirstFailed(const QString& peer, const QString& error);

    /**
     * @brief A lookupRemoteForFriend() ended (17h). @p peer is their store key when found (friendFirstReady() follows), or
     *        an address nobody was found at kept by nobody; @p status a dmwire::Lookup::Status.
     */
    void friendLookupDone(const QString& name, const QString& alias, const QString& peer, int status);

    /** @brief A held request's first message is a friend request (17h): it belongs under Friends › Pending. */
    void friendRequestHeld(const QString& peer, qint64 atMs);

    /** @brief A request held here went without an answer (its sender canceled it, or it was dropped) (17h). */
    void heldRequestGone(const QString& peer);

private slots:
    /**
     * @brief Verifies a fetched bundle, then asks a person or sets up device sessions.
     * @param bundle The bundle, shapes checked.
     */
    void onPrekeyBundleReceived(const synapsys::controller::dmwire::Bundle& bundle);

    /**
     * @brief Reports a bundle the server would not supply.
     * @param userId The user it was asked for.
     * @param error Why it was refused.
     */
    void onPrekeyBundleFailed(const QString& userId, const QString& error);

    /**
     * @brief Completes a silent device session, or holds a person's request and asks the user about it.
     * @param request The request.
     */
    void onDmRequestReceived(const synapsys::controller::dmwire::Request& request);

    /**
     * @brief Checks a peer's identity keys before completing a handshake.
     * @param userId The identity's owner.
     * @param dhPublicKey Their X25519 identity key.
     * @param signPublicKey Their Ed25519 identity key.
     * @param timestampMs When the server assembled the response.
     * @param serverSignature The server's signature over it.
     * @param log Its proof in the key log (17b-2); missing or bad, refused as a bad signature is.
     */
    void onDmIdentityReceived(const QString& userId, const QByteArray& dhPublicKey,
                               const QByteArray& signPublicKey, qint64 timestampMs,
                               const QByteArray& serverSignature, const QJsonObject& log);

    /**
     * @brief Reports an identity the server would not supply.
     * @param userId The user it was asked for.
     * @param error Why it was refused.
     */
    void onDmIdentityFailed(const QString& userId, const QString& error);

    /**
     * @brief Completes a handshake the peer has accepted, with every device of theirs that was asked.
     * @param fromUserId The peer who accepted.
     * @param fromDeviceId Their device that answered.
     */
    void onDmRequestAccepted(const QString& fromUserId, const QString& fromDeviceId);

    /**
     * @brief Drops a request the peer refused, or one device's that could not answer.
     * @param fromUserId The peer who refused.
     * @param fromDeviceId Their device that answered.
     * @param reason "KEYS" when their device could not answer it; empty when they declined.
     */
    void onDmRequestRejected(const QString& fromUserId, const QString& fromDeviceId, const QString& reason);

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
     * @param userId The sender.
     */
    void finishRequest(const QString& userId);

    /** @brief Notes a request as dealt with, so the same one sent again is not asked about. */
    void rememberAnswered(const QByteArray& ephemeralPublicKey);

    /**
     * @brief Runs the responder's half of one device's request and stores the session.
     * @param userId The requester (oneself for an own device).
     * @param request Its fields.
     * @param dhPublicKey The requester's X25519 identity key, verified or pinned.
     * @param answerKeys Whether a request this device can never answer is refused with KEYS (said to its sender).
     * @return Whether the session is stored.
     */
    bool completeRequest(const QString& userId, const PendingIncomingDmRequest& request,
                         const QByteArray& dhPublicKey, bool answerKeys);

    /** @brief Completes the silent device requests parked until @p userId's identity was known. */
    void completeParked(const QString& userId, const QByteArray& dhPublicKey);

    /**
     * @brief A verified bundle's devices: sessions for those without one, none for those gone.
     * @param userId Whose.
     * @param dhPublicKey Their identity key.
     * @param verified The verified list and parts.
     * @return How many sessions were set up.
     */
    int setUpDeviceSessions(const QString& userId, const QByteArray& dhPublicKey,
                            const network::DmHandshakeService::VerifiedBundle& verified);

    /**
     * @brief Keeps a verified list, and drops the sessions of devices no longer on it.
     * @return The update; refused (Stale, Conflict) when the server handed out an older list.
     */
    network::DeviceList::Update keepList(const QString& userId, const network::DeviceList& list);

    /** @return One's own user id, as a decimal. */
    QString ownUserId() const;

    /**
     * @brief A party on this server, as the safety number names them.
     * @param userId Their id here, as it arrived.
     */
    crypto::DmAddress here(const QString& userId) const;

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

    /** @brief Requests we sent, awaiting the peer's answer. */
    QHash<QString, PendingOutgoingDmRequest> pendingOutgoingDmRequests_;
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

    /** @brief See setClosedTest(). */
    std::function<bool(const QString&)> closedTest_;

    /** @brief See setFriendTest(), setOnlyFriendsTest(), setFriendRequestTest() (17h). */
    std::function<bool(const QString&)> friendTest_;
    std::function<bool()> onlyFriendsTest_;
    std::function<bool(const QString&)> friendRequestTest_;

    /** @brief People on this server a friend request is being set up for: their bundle is for that (17h). */
    QSet<QString> friendFirst_;

    /** @brief Remote lookups (tag/name) asked for a friend request: answered by friendLookupDone(), never a row (17h). */
    QSet<QString> friendLookups_;

    /** @brief A contact link's identity fingerprint per friend request being set up (by user id, or tag/name): checked
     *         against the keys found before anything is pinned (17h). */
    QHash<QString, QByteArray> friendPins_;

    /** @brief When this device canceled a request, by peer: an accept crossing the cancel is not taken (17h). */
    QHash<QString, qint64> canceledAt_;

    /** @brief Held requests not shown yet: their preview says whether they are friend requests (17h, settleHidden()). */
    QSet<QString> hiddenHeld_;

    /** @brief Sessions for a friend request to someone on this server, made from a verified bundle (17h). */
    void setUpLocalFirst(const dmwire::Bundle& bundle, const network::DmHandshakeService::VerifiedBundle& verified);

    /** @brief Whether @p userId is a friend (friendTest_), and a request of theirs is accepted unasked. */
    bool isFriend(const QString& userId) const { return friendTest_ && friendTest_(userId); }

    /** @brief After a decline: the row goes, or is Active again while a conversation is here (plexuspeople::afterDecline). */
    void afterDecline(const QString& userId);

    /** @brief Another own device's request was accepted: the conversation starts here (plexuspeople::acceptWithoutRequestHere). */
    void adoptAcceptElsewhere(const QString& peer);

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

    /**
     * @brief The display name for a user id.
     * @param userId The user to name.
     * @return Their username, or the id itself if the roster has no entry.
     */
    QString usernameForUserId(const QString& userId) const;

    /**
     * @brief What a user id is shown as, where only showing is asked.
     * @param userId The user to name.
     * @return Their display name, else as usernameForUserId().
     */
    QString shownNameForUserId(const QString& userId) const;

    /**
     * @brief Pins a peer's DM identity, or asks before accepting a changed one.
     *
     * A server that substitutes a key signs the substitute perfectly well, so
     * noticing the change is the only thing that catches it. Both bundle paths
     * go through here before any key agreement.
     *
     * @param userId The identity's owner.
     * @param dhPublicKey Their X25519 identity key.
     * @param signPublicKey Their Ed25519 identity key.
     * @return true if the handshake may proceed.
     */
    bool trustPeerIdentity(const QString& userId,
                           const QByteArray& dhPublicKey,
                           const QByteArray& signPublicKey);

    /**
     * @brief Shows the safety number for a peer and records the answer.
     *
     * Pinning catches a key that changes later; only a human comparing this
     * number catches one substituted at first contact.
     *
     * @param userId The peer to show it for.
     */
    void showSafetyNumber(const QString& userId);

    /** @brief Holds a pending request for verification, in place of asking (17b); its frame is let go. */
    void holdRequest(const QString& fromUserId);

    /** @brief Identities asked for by fetchIdentity(), not answered yet. */
    QSet<QString> identityWanted_;

    /**
     * @brief Pushes the stored verified state onto the conversation row.
     * @param userId The conversation to refresh.
     */
    void refreshVerifiedBadge(const QString& userId);

    /**
     * @brief Tells the user, once, that the pinned contacts' file was damaged and set aside.
     *
     * Asked after the call that found it, from the event loop, never from inside it.
     */
    void reportDamagedPeers();

    /** @brief Holds a person's request from a linked server: never asked about, kept with its first message. */
    void holdRemoteRequest(const dmwire::Request& r);

    /** @brief An accept from a held row did not go through: the row stays held, marked for a retry. */
    void heldAcceptFailed(const QString& userId);

    /** @brief Opens a held request's first message with this device's signed prekey alone, for its preview. */
    void previewHeld(const QString& userId, const QByteArray& dhPublicKey);

    /** @brief After a preview (17h): a friend request goes under Friends; anything else held hidden is shown, or dropped. */
    void settleHidden(const QString& userId, bool friendRequest);

    /** @brief Reads back requests made ready for a first message before a restart; whether any wait. */
    bool restorePendingFirst(const QString& peer);

    /** @brief Drops a request this account sent, on this device only: keys zeroed, stores, row (17g-3b). */
    void dropOutgoingRequest(const QString& peerUserId);

    /** @brief A found lookup: the person's keys checked and pinned, sessions with their devices made. */
    void setUpRemote(const dmwire::Bundle& bundle, bool quiet = false);

    /**
     * @brief A lookup found nobody at @p name on the server aliased @p alias (17g-2b): the same pending conversation
     *        a found one opens, under peer::unansweredKey(); its first message stays here.
     */
    void setUpUnanswered(const QString& name, const QString& alias);

    /** @brief A lookup asked, by "<tag>/<name in lower case>". */
    struct RemoteLookup {
        QString name;
        QString alias;
        QByteArray linkIdentityFp;   ///< A contact link's lookup (17g-3b): what it pins; empty for a typed name.
        QByteArray linkServerFp;     ///< A contact link's lookup: its server part (16 bytes).
        QString tag;                 ///< The server asked (its tag).
        quint64 seq = 0;             ///< When it was asked: the server answers in order, the oldest of a name first.
    };

    /** @brief Asks a linked server for a person; @p linkIdentityFp non-empty for a contact link's lookup. */
    void askRemote(const QString& name, const QString& alias, const QByteArray& linkIdentityFp, const QByteArray& linkServerFp);

    /** @brief Contact links' lookups (17g-3b), apart from typed ones: the same name on the same server never mixes them. */
    QHash<QString, RemoteLookup> linkLookups_;

    /** @brief Accepts this device sent, by person, with when (protocol 62: a NO_REQUEST answer acts only on these). */
    QHash<QString, qint64> acceptsSent_;
    quint64 lookupSeq_ = 0;

    /** @brief A contact link's lookup answered: checked, kept on a Match, said with remoteLinkChecked(). */
    void answerLinkLookup(const RemoteLookup& asked, const dmwire::Lookup& answer);

    /** @brief Keys a contact link's lookup matched, by store key, until openFromLink() (at most a few). */
    QHash<QString, dmwire::Bundle> linkBundles_;
    QHash<QString, RemoteLookup> lookups_;

    /** @brief Lookups typed before the linked servers were fetched, waiting for them (10 s at most). */
    QList<RemoteLookup> lookupsWaiting_;
    quint64 lookupsWaitRound_ = 0;

    /** @brief Runs the waiting lookups again; @p timedOut: still nothing known, so said not linked. */
    void flushWaitingLookups(bool timedOut);

    /** @brief Held requests from linked servers whose sender's identity was asked for, for the preview. */
    QSet<QString> previewWanted_;

    /** @brief Previews asked on this connection: once per row per connection. */
    QSet<QString> previewAsked_;
};

} // namespace synapsys::controller