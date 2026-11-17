/**
 * @file DmMessageController.h
 * @brief Owns DM message content: send, receive, edit, delete.
 * @author SashexSRB
 *
 * Encrypts, decrypts and relays DM content, keeps local history in step with
 * it, whether on disk or in ClientSession's ephemeral cache, and updates the
 * message list when the affected peer is the one on screen.
 *
 * It also carries the conversation's history mode. Switching it, either way,
 * takes both people: one asks, the other agrees, and each direction then
 * switches at a marker sent inside the conversation's own encryption (see
 * DmControl.h). What each side kept is therefore always the same.
 *
 * Since protocol 54 (linked devices) a message is sealed once (the body) and
 * its key once per device: each device of the person, each other device of
 * one's own (DM-v4, DmMessageCrypto). A message waits, up to kWaitMs, while
 * sessions with devices are being set up (DmSessionController), and is
 * sent again once when the server says the devices changed meanwhile. What
 * another device of one's own sent arrives as a copy and is shown as one's
 * own; controls between one's own devices (a request answered, a device's
 * name, new account keys) travel the same way, addressed to oneself.
 */

#pragma once

#include <QJsonObject>

#include <QObject>
#include <QString>
#include <QStringList>
#include <QByteArray>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>

#include <functional>

#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/DmRatchet.h"
#include "src/utils/DmControl.h"
#include "src/utils/DmMessageCrypto.h"
#include "src/utils/DmHistoryMode.h"
#include "src/network/DmSessionStore.h"
#include "src/network/DmConversationState.h"
#include "src/controllers/dm/DmWire.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/model/Message.h"

class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

class MessageController;
class UiController;

/**
 * @class DmMessageController
 * @brief Sends/receives/edits/deletes DM message content.
 */
class DmMessageController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller.
     * @param session The per-login session state.
     * @param messageController Parses server frames and emits application events.
     * @param uiController Manages page switching and the UI models.
     * @param socketManager The connection to the server.
     * @param prompts How the user is asked questions.
     * @param parent Qt parent object.
     */
    explicit DmMessageController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        network::SocketManager* socketManager,
        ui::IUserPrompts*       prompts,
        QObject*                parent = nullptr
    );

    /** @brief Connects MessageController's message signals. Call once. */
    void connectSignals();

    /**
     * @brief How messages learn whether sessions with a user's devices are known, and ask for them.
     *
     * Wired by the composition root to DmSessionController: sessionsReady(),
     * prepareSessions() and invalidateSessions(). Its deviceSessionsReady()
     * and deviceSessionsFailed() go to onSessionsReady() and onSessionsFailed().
     */
    void setSessionHooks(std::function<bool(const QString&)> ready, std::function<void(const QString&)> prepare,
                         std::function<void(const QString&)> invalidate);

    /**
     * @brief How messages learn whether this device is linked, and have one device's session set up again.
     *
     * Wired by the composition root: DmIdentityController::deviceState() is
     * Linked, and DmSessionController::resetDeviceSession(). Nothing is sent
     * while the device is not linked; without the hook it never is.
     */
    void setDeviceHooks(std::function<bool()> linked, std::function<void(const QString&, const QString&)> reset);

    /** @brief How long a message waits for sessions with every device before it is shown as not sent. */
    static constexpr qint64 kWaitMs = 10 * 1000;

    /**
     * @brief How long a control for one's own devices keeps waiting for a session that can send.
     *
     * A device linked a moment ago has no keys on the server yet; a request answered
     * meanwhile is still told to it once it has. Asked again every kWaitMs till then.
     */
    static constexpr qint64 kOwnWaitMs = 5LL * 60 * 1000;

    /** @brief Drops what waits to be sent and what was sent lately, wiping their text. Call on logout. */
    void clearPending();

    /**
     * @brief Whether what is sent in a conversation now is kept in memory only.
     * @param peerUserId The other participant.
     * @return true if outgoing messages are not written to disk.
     */
    bool isEphemeral(const QString& peerUserId) const;

    /**
     * @brief Whether a link written in a conversation may have its preview fetched.
     *
     * Never in one ephemeral either way, and never when its session is not
     * stored yet or cannot be read: the fetch tells the site the link is
     * being shared.
     *
     * @param peerUserId The other participant.
     * @return true only for a readable session that keeps history both ways.
     */
    bool mayFetchPreviews(const QString& peerUserId) const;

    /** @brief Events in a conversation's timeline that are not messages. */
    using Event = utils::DmHistoryMode::Event;

    /**
     * @brief The line shown for an event.
     * @param event What happened.
     * @param byMe Whether this side caused it.
     * @param peerName The other person's name.
     * @return The translated text.
     */
    static QString eventText(Event event, bool byMe, const QString& peerName);

    /**
     * @brief The name an event has in the history file.
     * @param event The event.
     * @return Its name, empty for events never written to disk.
     */
    static QString eventName(Event event);

    /**
     * @brief The event named in the history file.
     * @param name As written by eventName().
     * @return The event, or SessionEphemeral for an unknown name.
     */
    static Event eventFromName(const QString& name);

    /**
     * @brief Which way a device line goes, for the message list to draw it.
     * @param event The event.
     * @return "added" or "removed" for a contact's device change; empty for any other event.
     */
    static QString deviceChangeOf(Event event);

    /**
     * @brief A timeline divider showing an event.
     * @param text Its line.
     * @param when Where it goes in the timeline.
     * @return A message the list draws as a divider.
     */
    static model::Message divider(const QString& text, const QDateTime& when);

public slots:
    /**
     * @brief Asks the other person to switch the conversation's history on or off.
     *
     * Nothing changes until they agree; both directions then switch at
     * markers in the conversation itself.
     *
     * @param peerUserId The other participant.
     * @param keep true to keep history from here, false to stop keeping it.
     */
    void requestHistoryMode(const QString& peerUserId, bool keep);

    /**
     * @brief Tells the other person the conversation was saved elsewhere.
     * @param peerUserId The other participant.
     * @return false if the notice could not be sent.
     */
    bool sendExportNotice(const QString& peerUserId);

    /**
     * @brief Seals and sends one direct message.
     * @param toUserId The recipient.
     * @param plaintext The text to send.
     * @return false if it could not be sent; the user has been told.
     */
    bool sendDmMessage(const QString& toUserId, const QString& plaintext);

    /**
     * @brief Seals and sends an edit of a direct message.
     * @param toUserId The recipient.
     * @param messageId The message to edit.
     * @param newPlaintext The replacement text.
     */
    void sendDmMessageEdit(const QString& toUserId, const QString& messageId, const QString& newPlaintext);

    /**
     * @brief Deletes a direct message for both sides.
     *
     * The deletion travels inside the conversation's encryption, so only its
     * author can take a message back; the server is told as well, so a copy
     * still waiting in its mailbox goes too.
     *
     * @param toUserId The recipient.
     * @param messageId The message to delete.
     */
    void sendDmMessageDelete(const QString& toUserId, const QString& messageId);

    /**
     * @brief Tells the peer, inside the conversation's encryption, that this side is ending it.
     * @param peerUserId The other participant.
     * @return false if the marker could not be sent.
     */
    bool sendEndMarker(const QString& peerUserId);

    /**
     * @brief Pins or unpins a message of the conversation, for both sides, inside its encryption.
     * @param peerUserId The other participant.
     * @param messageId The message, either side's.
     * @param pin true to pin, false to unpin.
     * @return false if the marker could not be sent; the user has been told.
     */
    bool sendDmPin(const QString& peerUserId, const QString& messageId, bool pin);

    /**
     * @brief Sends a call signal (ring, answer, refusal, end) inside the conversation's encryption.
     * @param peerUserId The other participant.
     * @param signal Its fields; DmCallController says which.
     * @return false if it could not be sealed or sent; nothing is shown for it.
     */
    bool sendCallSignal(const QString& peerUserId, const QJsonObject& signal);

    /**
     * @brief Writes a call's line into the conversation: kept with its history when both sides keep it.
     * @param peerUserId The other participant.
     * @param outcome "ended:<seconds>", "missed", "declined", "noanswer", or "unavailable:<alias>": a ring from a linked
     *        server's person this server cannot take (17g-4b), with their server's alias here (empty: "their server").
     * @param byMe Whether this side did it (declined) or started the call.
     */
    void recordCall(const QString& peerUserId, const QString& outcome, bool byMe);

    /**
     * @brief Asks the other side's call view to open "Compare safety words" too (17b).
     * @param peerUserId The other participant.
     * @param nonce 32 lower-case hex digits, fresh for each opening.
     * @return false if it could not be sealed or sent.
     */
    bool sendVerifyCall(const QString& peerUserId, const QString& nonce);

    /**
     * @brief Sends a friend marker or a presence (17h, DmControl::encodeFriend() / encodePresence()), as a call signal:
     *        nothing shown either side. A friend request to someone whose request waits for its first message is that
     *        first message.
     * @return false when it is neither, or it could not be sealed.
     */
    bool sendFriendMarker(const QString& peerUserId, const QString& marker);

    /**
     * @return How many DMs other than presence this device sent in the last @p windowMs before @p nowMs (17h): presence
     *         waits behind them, as the account's DM budget is shared (CHAT_RATE_LIMIT).
     */
    int sentWithin(qint64 nowMs, qint64 windowMs) const;

    /**
     * @brief Tells a verified conversation this device's latest key log head (17b-2), nothing shown.
     * @param peerUserId The other side.
     * @param payload The head, as keylog::gossipPayload() writes it.
     * @return false if it is not a well-formed marker, or could not be sealed or sent.
     */
    bool sendLogHead(const QString& peerUserId, const QString& payload);

    /**
     * @brief Tells a verified conversation with a linked server's person a server's head as this device holds it
     *        (17g-2b, "peer-head:"), nothing shown.
     * @param peerUserId The other side (a remote store key).
     * @param payload The server and head, as keylog::peerHeadPayload() writes them.
     * @return false if it is not a well-formed marker, not such a conversation, or could not be sealed or sent.
     */
    bool sendPeerHead(const QString& peerUserId, const QString& payload);

    /**
     * @brief Writes "Verified with robin's contact link" into the conversation (17b).
     * @param peerUserId The person whose link was opened.
     */
    void recordVerifiedByLink(const QString& peerUserId);

    /**
     * @brief Writes "<alias>'s key changed. This conversation was with its old key." into a conversation with a
     *        person on a linked server whose key was replaced (17g-2); once per conversation (PlexusPeersStore).
     */
    void recordServerKeyChanged(const QString& peerUserId, const QString& alias);

    /**
     * @brief After recordServerKeyChanged(): the person was verified with a contact link for their server's old key
     *        (17g-3b), so the verification says nothing about whoever answers under the new one.
     */
    void recordLinkKeyOld(const QString& peerUserId);

    /** @brief Forgets every send followed to @p peerUserId (a request canceled, 17g-3b). */
    void forgetSendsTo(const QString& peerUserId);

    /**
     * @brief Writes the line that closes a conversation with a linked server's person (17g-3): "<name@alias> can no
     *        longer be reached here; write again to start a new request." or "Your server blocked <name@alias>."
     * @param peerUserId Their store key.
     * @param forgotten Their account is gone there (END forgotten), else this server's operator blocked them.
     */
    void recordClosedByServer(const QString& peerUserId, bool forgotten);


    /** @return The words of a call's line; see recordCall(). */
    static QString callLineText(const QString& outcome, bool byMe, const QString& peerName);

    /**
     * @brief Reacts to a message of the conversation, or takes the reaction back, on both sides.
     * @param key What with; see expressions::isReactionKey().
     * @return false if it could not be sent, or would be one kind too many.
     */
    bool sendDmReaction(const QString& peerUserId, const QString& messageId, const QString& key, bool on);

    /**
     * @brief Sends a marker to one's own other devices only (request-answered, device-name, account-keys).
     * @param marker As DmControl encodes it.
     * @return false if it could not be sealed; true too when there is no other device to tell.
     */
    bool sendOwnControl(const QString& marker);

    /** @brief Sessions with @p userId's devices are known now: what waited for them goes. */
    void onSessionsReady(const QString& userId);

    /**
     * @brief This device set up sessions with devices of @p userId (DmSessionController::deviceSessionsStarted()).
     *
     * Unless a message to them goes out with the sessions' readiness, an
     * empty control follows at once, so their side has a chain to send on.
     */
    void onSessionsStarted(const QString& userId);

    /**
     * @brief A request sent from here was accepted (17d-3, E2): an empty control to each of the peer's
     *        devices at once, so the accepting side has a chain and can write first.
     * @param userId Who accepted.
     */
    void onOutgoingRequestAccepted(const QString& userId);

    /** @brief This device is linked now: what waited for that asks for its sessions, and goes. */
    void onDeviceLinked();

    /** @brief Sessions with @p userId's devices could not be set up: what waited for them is not sent. */
    void onSessionsFailed(const QString& userId, const QString& error);

    /**
     * @brief Writes "added a device" / "removed a device" into a conversation (DmSessionController::peerDevicesChanged).
     * @param peerUserId The contact.
     * @param added Whether a device came.
     * @param removed Whether a device went.
     */
    void recordDeviceChange(const QString& peerUserId, bool added, bool removed);

public:
    /**
     * @brief Which conversations the home server closed (17g-3, DmConversationController::isClosed()): nothing more
     *        goes to them from here, not a message, an edit, a reaction, a pin or a Retry.
     */
    void setClosedTest(std::function<bool(const QString&)> closed) { closedTest_ = std::move(closed); }

    /** @return Whether setClosedTest() says @p peerUserId's conversation is closed. */
    bool isClosed(const QString& peerUserId) const { return closedTest_ && closedTest_(peerUserId); }

    /** @return What a linked server's person's stickers, mentions, channels and roles become here (17g-3), translated. */
    static plexuspeople::NeutralWords neutralWords();

    /**
     * @brief How a request to someone on a linked server takes its first message (17g-2): DmSessionController's.
     * @param awaiting Whether a request to the peer waits for its first message.
     * @param sendFirst Sends the requests with it (dmwire::firstMessage()); false when none waited.
     */
    void setRemoteFirstHooks(std::function<bool(const QString&)> awaiting,
                             std::function<bool(const QString&, const QJsonObject&)> sendFirst);

    /**
     * @brief The rest of a request's first message (17g-2b): DmSessionController's.
     * @param keepHere Keeps the first message to an address nobody was found at (it never leaves); false when none waited.
     * @param reopen Makes a request whose first message was not sent wait for it again (Retry); false when it cannot.
     */
    void setFirstMessageHooks(std::function<bool(const QString&)> keepHere, std::function<bool(const QString&)> reopen);

    /**
     * @brief Retry under a message to a linked server's person that was refused or expired (17g-2b): sealed again
     *        with the same message id and a new send id (17g-2a decision 8); a first message goes with its requests again.
     * @return Whether it went on its way.
     */
    bool retrySend(const QString& peerUserId, const QString& messageId);

    /** @brief Puts what is known of the sends to @p peerUserId into the open conversation's rows (opened again, 17g-2b). */
    void showSendStates(const QString& peerUserId);

    /** @brief Reads the account's kept send states back (17g-2b), once its vault is open. */
    void loadSendStates();

    /** @brief Writes what is pending and forgets every send state (sign-out). */
    void forgetSendStates();

    /**
     * @brief Moves the kept first messages to addresses nobody was found at along their lifecycle (17g-2b,
     *        plexusui::unansweredState()): on every change of the linked servers, hourly, and when one is kept.
     */
    void tickUnanswered();

    /** @return The file the account's send states are kept in. */
    static QString sendStatesPath(const QString& accountId);

    /** @brief A held request's first message, now that its session is made: read like any message (17g-2). */
    void takeFirstMessage(const synapsys::controller::dmwire::Incoming& message) { onDmMessageReceived(message); }

    /** @brief Where each send to someone on a linked server stands, by its send id (17g-2). */
    const dmwire::SendStates& sendStates() const { return sendStates_; }

    /** @brief The home server queued a remote send (SEND_RESPONSE {queued, sendId}). */
    void onSendQueued(const QString& sendId);

    /** @brief The home server refused a remote send outright (SEND_RESPONSE or MAGIC_ERROR naming its send id). */
    void onSendRefused(const QString& sendId, const QString& error);

    /**
     * @brief A frame to a linked server's person was refused (MAGIC_ERROR without a send id): a request carrying their
     *        first message is that message's refusal.
     */
    void onPlexusRefused(const QString& peerUserId, const QString& code);

    /** @brief MAGIC_PLEXUS_DM_STATUS: a remote send was delivered, expired or refused. */
    void onPlexusStatus(const synapsys::controller::dmwire::Status& status);

    /** @brief A message another device of the account kept, read from the sync log or a sibling (17d-2). */
    struct SyncedMessage {
        QString id;
        bool own = false;         ///< Written by this account (else by the peer).
        QString body;
        qint64 timestampMs = 0;
    };

    /**
     * @brief Adds the messages this device lacks to a kept conversation, each where its time puts it.
     *
     * Never unread, never notified. A conversation that keeps nothing here
     * takes none; one this device has not heard of is made, as an own copy
     * makes it.
     *
     * @return How many were added.
     */
    int adoptSyncedMessages(const QString& peerUserId, const QList<SyncedMessage>& messages);

    /** @brief An edit another device kept: the stored message takes the text. @return Whether it was there. */
    bool adoptSyncedEdit(const QString& peerUserId, const QString& messageId, const QString& body);

    /** @brief A deletion another device kept: the stored message goes. @return Whether it was there. */
    bool adoptSyncedRemoval(const QString& peerUserId, const QString& messageId);

    /** @brief A pin another device set or took off (@p pinnedAtMs 0): stored, and the pins redrawn. */
    bool adoptSyncedPin(const QString& peerUserId, const QString& messageId, qint64 pinnedAtMs, const QString& pinnedBy);

signals:
    /**
     * @brief A send to someone on a linked server changed state (17g-2): the state lines of 17g-2b read it.
     * @param peerUserId The conversation.
     * @param messageId The message it carries; empty for a control.
     * @param state An int of dmwire::SendState.
     */
    void sendStateChanged(const QString& peerUserId, const QString& messageId, int state);

    /**
     * @brief A message of a conversation was pinned or unpinned, by either side.
     * @param peerUserId The conversation.
     */
    void pinsChanged(const QString& peerUserId);

    /**
     * @brief The peer ended the conversation, said inside the conversation itself.
     * @param peerUserId The other participant.
     */
    void sessionEndedByPeer(const QString& peerUserId);

    /**
     * @brief A call signal arrived, sealed in the conversation.
     * @param peerUserId Who sent it.
     * @param signal Its fields.
     * @param sentAtMs When it was sent, by the sender's clock.
     */
    void callSignalReceived(const QString& peerUserId, const QJsonObject& signal, qint64 sentAtMs);

    /**
     * @brief The other side opened "Compare safety words" in the conversation's call (17b).
     * @param peerUserId Who sent it.
     * @param nonce What tells this opening from the next.
     */
    void verifyCallReceived(const QString& peerUserId, const QString& nonce);

    /**
     * @brief The other side of a conversation told its latest key log head (17b-2); copies from one's own devices never come here.
     * @param peerUserId Who sent it.
     * @param payload What the marker carries; KeyLogController reads and checks it.
     */
    void logHeadReceived(const QString& peerUserId, const QString& payload);

    /** @brief A friend request (@p accept false) or its answer came from @p peerUserId (17h); FriendsController's. */
    void friendMarkerReceived(const QString& peerUserId, bool accept, qint64 sentAtMs);

    /** @brief A friend's presence came from one of their devices (17h): online, away or offline until @p untilMs. */
    void presenceReceived(const QString& peerUserId, const QString& deviceId, const QString& state, qint64 untilMs,
                          qint64 sentAtMs);

    /** @brief Another device of one's own sent its presence to a friend (its copy, 17h): which of them refreshes it. */
    void ownPresenceSeen(const QString& deviceId, const QString& state, qint64 untilMs);

    /** @brief Another device of one's own says a request to a linked server's person went (or ended) (17g-2b). */
    void remotePendingElsewhere(const QString& peerUserId, bool pending);

    /** @brief Another own device canceled the request it sent to @p peerUserId (17g-3b, "request-canceled:"). */
    void requestCanceledElsewhere(const QString& peerUserId);

    /** @brief A linked server's person told a server's head as they hold it (17g-2b); KeyLogController checks it. */
    void peerHeadReceived(const QString& peerUserId, const QString& payload);

    /**
     * @brief Another device of one's own sent a call signal to a person (its copy).
     *
     * An answer or a refusal there means this device stops ringing.
     *
     * @param peerUserId Whom it went to.
     * @param signal Its fields.
     */
    void ownCallSignalReceived(const QString& peerUserId, const QJsonObject& signal);

    /**
     * @brief Another device of one's own ended the conversation (its copy of the end marker).
     * @param peerUserId The conversation.
     */
    void sessionEndedByOwnDevice(const QString& peerUserId);

    /**
     * @brief Another device of one's own answered a person's request.
     * @param peerUserId Who asked.
     * @param accepted Whether it was accepted.
     */
    void requestAnsweredElsewhere(const QString& peerUserId, bool accepted);

    /**
     * @brief Another device of one's own named a device of the account.
     * @param deviceId The device.
     * @param name Its name, cleaned.
     */
    void ownDeviceNamed(const QString& deviceId, const QString& name);

    /**
     * @brief Another device of one's own sent the account keys (after a device was removed).
     * @param stored Whether they were taken (not older, not conflicting).
     * @param ringGrew Whether an SK came that this device did not hold, even with an older pair (17d-3).
     */
    void accountKeysReceived(bool stored, bool ringGrew);

    /**
     * @brief The conversation list's preview for this peer should update.
     * @param peerUserId The conversation that changed.
     * @param preview The text to show under its name.
     * @param markUnread Whether the row should be marked unread.
     */
    void lastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread);

    /**
     * @brief A direct message arrived that nobody is looking at.
     * @param fromUserId Who sent it.
     * @param displayName Their name.
     */
    void directMessageArrived(const QString& fromUserId, const QString& displayName);

    /**
     * @brief This peer's session may have changed; re-check the composer.
     * @param peerUserId The conversation affected.
     */
    void composerRefreshNeeded(const QString& peerUserId);

    /**
     * @brief A conversation's history mode changed.
     * @param peerUserId The conversation.
     * @param ephemeral Whether any of it is now kept off disk.
     */
    void historyModeChanged(const QString& peerUserId, bool ephemeral);

    /**
     * @brief A message was written to a conversation's history (sent, an own copy, or received): for the sync log.
     * @param own Written by this account.
     */
    void messageKept(const QString& peerUserId, const QString& messageId, bool own, const QString& body, qint64 timestampMs);

    /** @brief A stored message's text changed: for the sync log. */
    void messageEditKept(const QString& peerUserId, const QString& messageId, const QString& body);

    /** @brief A stored message was taken back: for the sync log. */
    void messageRemovalKept(const QString& peerUserId, const QString& messageId);

    /** @brief Messages from the sync log went into a conversation's history, perhaps between older ones. */
    void historyMerged(const QString& peerUserId);

    /**
     * @brief A message came from @p peerUserId (@p seen: in front of the user).
     *
     * Not for own messages: read positions come from the peer's messages only.
     */
    void messageArrived(const QString& peerUserId, const QString& messageId, qint64 timestampMs, bool seen);

    /** @brief Another own device's head in the sync log (sync-head control). */
    void syncHeadReceived(const QString& deviceId, quint64 counter, const QByteArray& hash);

    /**
     * @brief Another own device lacks the sync key of a version (keys-need marker, 17d-3).
     * @param deviceId The device asking.
     * @param version The SK version it lacks.
     */
    void keysNeeded(const QString& deviceId, quint32 version);

    /**
     * @brief Another device of one's own holds no SK of @p version either (its keys-none marker, 17d-3).
     * @param deviceId The device that said so.
     * @param version The version.
     */
    void keysAbsent(const QString& deviceId, quint32 version);

private slots:
    /**
     * @brief Opens one incoming message, edit, or copy of one's own, and acts on it.
     * @param message Its fields.
     */
    void onDmMessageReceived(const synapsys::controller::dmwire::Incoming& message);

    /**
     * @brief Reports a message the server would not deliver.
     * @param toUserId The intended recipient.
     * @param reason Why it was refused.
     * @param seq The send it refused (Outgoing::seq), 0 when that cannot be told: then every
     *        recent send to @p toUserId is taken as refused.
     */
    void onDmMessageRejected(const QString& toUserId, const QString& reason, quint64 seq = 0);

    /**
     * @brief The server answered a send or edit (MAGIC_DM_MESSAGE_SEND_RESPONSE), matched first in, first out.
     * @param toUserId Whom it names.
     * @param error Empty for a success, else why it was refused.
     */
    void onSendAnswered(const QString& toUserId, const QString& error);

private:
    /** @brief What one message is, for the way it fails. */
    enum class OutgoingKind {
        Message,  ///< Something the user wrote: shown already; not sent means Retry or Discard.
        Control,  ///< A marker the user did (pin, reaction, deletion, history): not sent means a warning.
        Call,     ///< A call signal: not sent means nothing shown.
        Own,      ///< To one's own devices: logged only.
        Empty     ///< An empty control that starts a new session's chains: logged only.
    };

    /** @brief One message on its way: sealed once its sessions are known. */
    struct Outgoing {
        QString peer;          ///< Whom it goes to (one's own id for one's own devices).
        QString sealedText;    ///< The envelope text (DmEnvelope::seal), wiped when done.
        qint64 timestampMs = 0;
        QString editOf;        ///< For an edit: the message it changes.
        OutgoingKind kind = OutgoingKind::Control;
        QString messageId;     ///< For a Message: its id, to take it back on Discard.
        bool resent = false;   ///< Sent again once already after DEVICES_CHANGED.
        quint64 seq = 0;       ///< Its number on the wire, for matching the server's answer; 0 before it went.
        qint64 sinceMs = 0;    ///< When it started waiting, or was sent.
        qint64 firstMs = 0;    ///< When it was first handed over to be sent.
        QString sendId;        ///< To a linked server's person (17g-2): this send's id; a new one each time it goes.
        QStringList files;     ///< To a linked server's person (17g-3): the attachment ids its home server pushes first.
    };

    /** @brief Records a remote send's state and tells the message model and whoever listens. */
    void noteSendState(const QString& sendId, dmwire::SendState state, const QString& error = QString(),
                       const QString& peer = QString(), bool named = true);

    dmwire::SendStates sendStates_;
    /** @brief The longest first message to a linked server's person, in UTF-8 bytes: sealed, it fits the request's cap. */
    static constexpr int kMaxFirstPlainBytes = 60 * 1024;

    QHash<QString, QString> firstSendIds_;   ///< Peer -> the send id of the first message its requests carried.
    std::function<bool(const QString&)> closedTest_;   ///< See setClosedTest().
    QSet<QString> autoResent_;                         ///< Messages sent once more by themselves after DEVICES_CHANGED.
    QHash<QString, QString> remoteTexts_;              ///< Message id -> words of a recent remote send (resend source).
    QList<qint64> recentSends_;                        ///< When this device sent DMs other than presence lately (sentWithin()).
    std::function<bool(const QString&)> awaitingFirst_;
    std::function<bool(const QString&, const QJsonObject&)> sendFirst_;
    std::function<bool(const QString&)> keepFirstHere_;
    QString sendStatesAccount_;              ///< Whose send states sendStates_ holds; empty before loadSendStates().
    QTimer* sendStatesSave_ = nullptr;       ///< Writes them a moment after a change.
    QTimer* unansweredTick_ = nullptr;       ///< tickUnanswered() hourly.

    /** @brief Writes the send states now (sealed under the master key; only conversations that keep history). */
    void saveSendStates();

    /** @brief Kept here instead of sent, for an address nobody was found at (17g-2b): edits, deletes, reactions, later messages. */
    void keepUnansweredHere(const Outgoing& out);
    std::function<bool(const QString&)> reopenFirst_;

    /** @brief Sends now if sessions are known, else waits for them (and asks). */
    bool deliver(Outgoing out);

    /** @brief Seals the body once and the key for every device, and sends. Throws when it cannot. */
    void transmit(Outgoing& out);

    /** @brief Whether this device is linked and @p userId's sessions are known (the hooks, or false without them). */
    bool ready(const QString& userId) const;

    /**
     * @brief Whether every session a message to @p peer goes through can send now.
     *
     * A responder that has heard nothing yet cannot, unless it keeps an
     * initiator aside from a collision: the message then waits for the other
     * side's first message, as for a missing session.
     */
    bool canSend(const QString& peer) const;

    /**
     * @brief Whether one's own list names another device but no session is held with any of them.
     *
     * The bundle the sessions were set up from may have come before that device
     * put its keys on the server. A control for one's own devices then waits
     * rather than go to nobody, and the sessions are asked for again (askOwnSessions()).
     */
    bool ownDevicesUnreached(const network::DeviceList& ownList) const;

    /** @brief Asks for the sessions with one's own devices again, at most once per kWaitMs / 2. */
    void askOwnSessions();

    /** @brief When askOwnSessions() last asked. */
    QElapsedTimer ownAsked_;

    /** @brief One device a message is sealed for. */
    struct Target { QString user; QString device; bool own; };

    /** @return Every device a message to @p peer is sealed for: theirs a session is held with, then one's own others. */
    QList<Target> targetsOf(const QString& peer, const network::DeviceList& ownList, const network::DeviceList& peerList) const;

    /** @brief What the user is told about something not sent, by the server's refusal (see fail()). */
    QString notSentText(const QString& reason, bool full, const QString& peerName) const;

    /** @brief Whether a send refused for @p reason may be tried again as it is. */
    static bool retryable(const QString& reason);

    /** @brief Sends what waits and can go now, in order. */
    void flushWaiting();

    /**
     * @brief A message that could not go: Retry or Discard, a warning, or nothing, by kind.
     * @param reason The server's refusal, for what the user is told; empty when it waited too long
     *        or could not be sealed (some device could not be reached).
     */
    void fail(Outgoing out, const QString& reason = QString());

    /** @brief Drops a message the user discarded: its record, wherever it is kept. */
    void discardSent(const QString& peerUserId, const QString& messageId);

    /** @brief Wipes an outgoing message's text. */
    static void wipe(Outgoing& out);

    /**
     * @brief Acts on a marker another device of one's own sent to oneself.
     * @param body The marker.
     * @param fromDeviceId The device that sent it.
     */
    void onOwnControl(const QString& body, const QString& fromDeviceId);

    /**
     * @brief Shows what another device of one's own sent to a person, as one's own.
     * @param peerUserId The conversation.
     * @param keep Whether its sender keeps it (the envelope's bit).
     * @param id The message's id.
     * @param body Its text or marker.
     * @param timestampMs When it was sent.
     */
    void onOwnCopy(const QString& peerUserId, bool keep, const QString& id, QString body, qint64 timestampMs);

    /**
     * @brief Applies an edit, the peer's or another own device's.
     * @param peerUserId The conversation.
     * @param authorUserId Who wrote the message (the peer, or oneself).
     * @param messageId The message it changes, as the frame names it.
     * @param keep The envelope's keep bit.
     * @param body The envelope's body.
     */
    void applyEdit(const QString& peerUserId, const QString& authorUserId, const QString& messageId, bool keep,
                   const QString& body);

    /** @brief A received message (not a marker) from the peer, shown and kept as agreed. */
    void onPeerMessage(const QString& fromUserId, bool keep, const QString& id, const QString& plaintext, qint64 timestampMs);

    /** @brief Applies a deletion of one's own message (here, or from another own device). */
    void applyOwnDelete(const QString& peerUserId, const QString& messageId, bool release);

    /** @brief Whether @p authorUserId wrote message @p messageId of the conversation. */
    bool authoredBy(const QString& peerUserId, const QString& authorUserId, const QString& messageId) const;

    /** @return One's own user id, as a decimal. */
    QString ownUserId() const;

    /** @brief See setSessionHooks(). */
    std::function<bool(const QString&)> sessionsReady_;
    std::function<void(const QString&)> prepareSessions_;
    std::function<void(const QString&)> invalidateSessions_;

    /** @brief See setDeviceHooks(). */
    std::function<bool()> linked_;
    std::function<void(const QString&, const QString&)> resetSession_;

    /** @brief Users with sessions set up just now that no message has gone through yet (onSessionsStarted()). */
    QSet<QString> emptyControlWanted_;

    /** @brief Messages waiting for sessions, in the order they were written. */
    QList<Outgoing> waiting_;

    /** @brief Messages sent lately, kept for one resend after DEVICES_CHANGED. */
    QList<Outgoing> recent_;

    /** @brief The sends waiting for the server's answer, oldest first (C7: only the refused one is sent again). */
    dmwire::AnswerQueue answers_;

    /** @brief The number the next send gets. */
    quint64 nextSeq_ = 0;

    /** @brief Messages from each device (user/device) that failed to decrypt in a row. */
    QHash<QString, int> decryptFailures_;

    /** @brief When each device's session was last set up again for failing (user/device). */
    QHash<QString, QElapsedTimer> sessionResets_;

    /** @brief Failures in a row from one device before its session is set up again. */
    static constexpr int kFailuresBeforeReset = 3;

    /** @brief At most one such setup per device in this long. */
    static constexpr qint64 kResetQuietMs = 10LL * 60 * 1000;

    /**
     * @brief Counts a message from a device that did not decrypt; the third in a row sets its session up again.
     * @param userId The sender (one's own id for one's own devices).
     * @param deviceId The device.
     */
    void noteDecryptFailure(const QString& userId, const QString& deviceId);

    /** @brief How long a sent message is kept for a resend, in milliseconds. */
    static constexpr qint64 kRecentMs = 15 * 1000;

    /** @brief Checks the waiting messages' time once a second while any wait. */
    QTimer* waitTimer_ = nullptr;

    /**
     * @brief Applies a deletion the peer sent inside the conversation.
     * @param fromUserId The sender.
     * @param messageId The message to delete; only one of theirs is.
     */
    void applyPeerDelete(const QString& fromUserId, const QString& messageId);

    /**
     * @brief Pins or unpins a message of a conversation where it is kept: the history file, or this session.
     * @param peerUserId The conversation.
     * @param messageId The message.
     * @param pin true to pin, false to unpin.
     * @param byUserId Who did it.
     * @return Whether it changed.
     */
    bool applyPin(const QString& peerUserId, const QString& messageId, bool pin, const QString& byUserId);

    /**
     * @brief Keeps a reaction on a message of the conversation, wherever the message is kept.
     * @return false if there is no such message, nothing changed, or it would be one kind too many.
     */
    bool applyReaction(const QString& peerUserId, const QString& messageId, const QString& key, bool on, quint64 byUserId);

    /**
     * @brief Deletes this machine's copies of a stored DM message's images.
     * @param peerUserId The other participant.
     * @param authorUserId Who wrote the message.
     * @param messageId The message's id.
     * @param release Also have the server drop what it still holds of them.
     */
    void forgetImagesOf(const QString& peerUserId, const QString& authorUserId, const QString& messageId, bool release);

    /**
     * @brief Whether a message in a conversation was written by the peer.
     *
     * An edit or a delete from the other side applies only to their own
     * messages; without this check they could rewrite ours.
     *
     * @param peerUserId The other participant.
     * @param messageId The message's id.
     * @return true if the peer sent it.
     */
    bool peerAuthored(const QString& peerUserId, const QString& messageId) const;

    /**
     * @brief Whether any message in the conversation, by either side, already has @p messageId.
     *
     * A message that arrives under an id already used is dropped: it could
     * only be meant to make an edit or a deletion land on the other one.
     *
     * @param unreadable Set to whether the conversation's saved history could not be read, so the
     *                   answer is "no" only for lack of anything to compare with.
     */
    bool idTaken(const QString& peerUserId, const QString& messageId, bool* unreadable = nullptr) const;

    /**
     * @brief Says, once a login per person, that a conversation's saved history cannot be read.
     * @param peerUserId The conversation.
     */
    void noteUnreadableHistory(const QString& peerUserId);

    /**
     * @brief Notes, once, a peer whose keep bit says other than this side expects.
     *
     * They differ only if the two sides were told different modes, or one
     * side is not doing what it said. Either way the message is kept only if
     * both say so; this tells the user that the two sides disagree.
     *
     * @param peerUserId The other participant.
     * @param peerKeeps The bit the message came with.
     * @param keepIncoming Whether this side has agreed to keep what the peer sends.
     */
    void noteKeepBit(const QString& peerUserId, bool peerKeeps, bool keepIncoming);

    /**
     * @brief Seals @p body in its envelope and sends it to every device of the conversation.
     *
     * The envelope carries this side's keep bit and the message's id, sealed
     * with the text; see DmEnvelope. Each device session is written back
     * before the message goes out, the same as for every message.
     *
     * @param toUserId The recipient.
     * @param body The text or marker.
     * @param timestampMs Its send time.
     * @param kind How it fails, if it does.
     * @param messageId The message's id; a fresh one when empty.
     * @return false if it could not be sealed.
     */
    bool sealAndSend(const QString& toUserId, const QString& body, qint64 timestampMs,
                     OutgoingKind kind = OutgoingKind::Control, const QString& messageId = {});

    /**
     * @brief Sends one marker, then changes the conversation's agreement.
     * @param toUserId The recipient.
     * @param kind The marker.
     * @param change Applied to the agreement once the marker is on its way.
     * @return false if it could not be sent.
     */
    bool sendControl(const QString& toUserId, utils::DmControl::Kind kind,
                     const std::function<void(network::DmConversationState::State&)>& change = {});

    /**
     * @brief Acts on a history marker that arrived from the peer.
     * @param fromUserId Its sender.
     * @param kind What it says.
     */
    void onControl(const QString& fromUserId, utils::DmControl::Kind kind);

    /**
     * @brief Carries out one step of a history switch: its marker, state and event.
     * @param peerUserId The conversation.
     * @param step What the rules say to do.
     * @return false if its marker could not be sent; nothing else is done then.
     */
    bool applyStep(const QString& peerUserId, const utils::DmHistoryMode::Step& step);

    /**
     * @brief Asks whether to switch a conversation's history as the peer asked, once the app lock is not up.
     *
     * A question put while the lock covers the window is closed by it, and
     * that is no answer: the question is held and asked when the lock closes.
     *
     * @param peerUserId The conversation.
     * @param keep Whether the peer asked to keep history (else to stop keeping it).
     */
    void askHistoryQuestion(const QString& peerUserId, bool keep);

    /**
     * @brief Records an event in the timeline and shows it if the conversation is open.
     * @param peerUserId The conversation.
     * @param event What happened.
     * @param byMe Whether this side caused it.
     * @param toDisk Written to the history file, rather than kept for this session only.
     * @param target For a pin, the message pinned.
     */
    void recordEvent(const QString& peerUserId, Event event, bool byMe, bool toDisk, const QString& target = {});

    /**
     * @brief A party on this server, as DM associated data names them.
     * @param userId Their id here, as it arrived.
     */
    crypto::DmAddress here(const QString& userId) const;

    /** @brief This account, as DM associated data names it. */
    crypto::DmAddress self() const;

    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief Parses server frames and emits application events. */
    MessageController*      messageController_;

    /** @brief Manages page switching and the UI models. */
    UiController*           uiController_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief How the user is asked questions. */
    ui::IUserPrompts*       prompts_;

    /**
     * @brief Per peer, the disagreement last noted by noteKeepBit().
     *
     * 0 none, 1 the peer keeps what this side does not, 2 the peer keeps
     * nothing although this side would. For this login only.
     */
    QHash<QString, int> keepNotices_;

    /** @brief Peers whose unreadable history has been said so, this run. */
    QSet<QString> unreadableNoticed_;

    /** @brief A history question held back by the app lock. */
    struct HeldQuestion {
        QString accountId;  ///< The account it came to.
        bool keep = false;  ///< Whether the peer asked to keep history.
    };

    /** @brief Per peer, the question waiting for the lock to close (the last one asked wins). */
    QHash<QString, HeldQuestion> heldQuestions_;

    /**
     * @brief Peers (by account and id) whose history question is queued, open or held.
     *
     * One at a time: a peer that sends one request marker after another
     * gets one question, not a stack of app-modal boxes.
     */
    QSet<QString> historyAsked_;

    /** @brief Per peer and mode (account, id, "on" or "off"), when the user last said no; see kDeclinedAskedAgainMs. */
    QHash<QString, QElapsedTimer> historyDeclined_;

    /** @brief How long a "no" to a history request is remembered, in milliseconds. */
    static constexpr qint64 kDeclinedAskedAgainMs = 10 * 60 * 1000;

    /** @return The key of historyAsked_ and historyDeclined_ for a peer, and a mode when it is about one. */
    static QString historyKey(const QString& accountId, const QString& peerUserId, const QString& mode = QString());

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
     * @brief The conversation-list preview for a message.
     * @param plaintext The message text, markup included.
     * @return One line, reply header removed and mentions named.
     */
    QString previewOf(const QString& plaintext) const;
};

} // namespace synapsys::controller