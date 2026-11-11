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
 */

#pragma once

#include <QJsonObject>

#include <QObject>
#include <QString>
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
#include "src/model/Message.h"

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
     * @param outcome "ended:<seconds>", "missed", "declined" or "noanswer".
     * @param byMe Whether this side did it (declined) or started the call.
     */
    void recordCall(const QString& peerUserId, const QString& outcome, bool byMe);

    /** @return The words of a call's line; see recordCall(). */
    static QString callLineText(const QString& outcome, bool byMe, const QString& peerName);

    /**
     * @brief Reacts to a message of the conversation, or takes the reaction back, on both sides.
     * @param key What with; see expressions::isReactionKey().
     * @return false if it could not be sent, or would be one kind too many.
     */
    bool sendDmReaction(const QString& peerUserId, const QString& messageId, const QString& key, bool on);

signals:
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

private slots:
    /**
     * @brief Opens and displays one incoming direct message.
     * @param fromUserId The sender.
     * @param header The ratchet header it arrived with.
     * @param ciphertext The sealed text.
     * @param nonce The nonce it was sealed with.
     * @param timestampMs When it was sent.
     */
    void onDmMessageReceived(const QString& fromUserId, const crypto::DmRatchet::Header& header,
                                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);

    /**
     * @brief Reports a message the server would not deliver.
     * @param toUserId The intended recipient.
     * @param reason Why it was refused.
     */
    void onDmMessageRejected(const QString& toUserId, const QString& reason);

    /**
     * @brief Applies an incoming edit of a direct message.
     * @param fromUserId The sender.
     * @param messageId The message being edited.
     * @param header The ratchet header it arrived with.
     * @param ciphertext The newly sealed text.
     * @param nonce The nonce it was sealed with.
     * @param timestampMs When the edit was made.
     */
    void onDmMessageEditReceived(const QString& fromUserId, const QString& messageId,
                                const crypto::DmRatchet::Header& header,
                                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs);

private:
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
     * @brief Advances the ratchet, seals @p body in its envelope and sends it.
     *
     * The envelope carries this side's keep bit and the message's id, sealed
     * with the text; see DmEnvelope. The session is written back before the
     * message goes out, the same as for every message.
     *
     * @param toUserId The recipient.
     * @param body The text or marker.
     * @param timestampMs Its send time.
     * @param session The loaded session, updated in place.
     * @param messageId The message's id; a fresh one when empty.
     */
    void sealAndSend(const QString& toUserId, const QString& body, qint64 timestampMs,
                     network::DmSessionStore::Session& session, const QString& messageId = {});

    /**
     * @brief Sends one marker, loading and writing the session around it.
     * @param toUserId The recipient.
     * @param kind The marker.
     * @param change Applied to the session once the marker is out.
     * @return false if it could not be sent.
     */
    bool sendControl(const QString& toUserId, utils::DmControl::Kind kind,
                     const std::function<void(network::DmSessionStore::Session&)>& change = {});

    /**
     * @brief Acts on a marker that arrived.
     * @param fromUserId Its sender.
     * @param kind What it says.
     * @param session The sender's session, ratchet already advanced; written back here.
     */
    void onControl(const QString& fromUserId, utils::DmControl::Kind kind, network::DmSessionStore::Session& session);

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