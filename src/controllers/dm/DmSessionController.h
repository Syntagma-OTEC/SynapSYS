/**
 * @file DmSessionController.h
 * @brief Owns DM handshake lifecycle: requests, accept/reject/end.
 * @author SashexSRB
 *
 * Runs the X3DH handshake, carries the request, accept, reject and end
 * messages, and owns the on-disk session store. Message content lives in
 * DmMessageController and view state in DmConversationController.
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
     * @struct PendingIncomingDmRequest
     * @brief A request from a peer, held until the user answers it.
     */
    struct PendingIncomingDmRequest {
        QByteArray ephemeralPublicKey; ///< The initiator's X3DH ephemeral key.
        qint64 spkKeyId = 0;           ///< Which of our signed prekeys they used.
        bool hasOpk = false;           ///< Whether they used a one-time prekey.
        qint64 opkKeyId = 0;           ///< Which one-time prekey, if any.
        bool ephemeral = false;        ///< Whether they asked for no history.
        bool waitingForUnlock = false; ///< Not asked yet: the app lock was up when it came.
        quint64 mailboxToken = 0;      ///< Keeps its frame from being acknowledged until it is answered.
        bool accepted = false;         ///< The user said yes, and the sender's identity was asked for.
    };

    /**
     * @struct PendingOutgoingDmRequest
     * @brief A request we sent, held until the peer accepts it.
     */
    struct PendingOutgoingDmRequest {
        QByteArray sessionKey; ///< Already computed; held until the accept confirms.

        /**
         * @brief The peer's signed prekey, kept for the ratchet's first step.
         *
         * The initiator's first message has to be addressed to a ratchet key of
         * theirs, and this is the only one it can know before they reply. Held
         * because the bundle is gone by the time the accept arrives.
         */
        QByteArray peerSpkPublicKey;

        bool ephemeral = false; ///< Whether we asked for no history.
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

    /** @brief Connects MessageController's and the DM view's session signals. Call once. */
    void connectSignals();


    /**
     * @brief Sets how the peer is told, inside the conversation, that this side is ending it.
     * @param sender Sends the end marker; returns whether it went.
     */
    void setEndMarkerSender(std::function<bool(const QString&)> sender);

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
     * @brief The server says the peer ended the conversation.
     *
     * Noted, not acted on: the peer's own marker, inside the conversation,
     * is what ends it (see onDmSessionEndedByPeer).
     *
     * @param fromUserId The peer.
     */
    void onDmSessionEndNoticed(const QString& fromUserId);

signals:
    /**
     * @brief A conversation's verified state changed.
     * @param peerUserId The conversation affected.
     * @param verified Whether the safety number was confirmed.
     */
    void conversationVerifiedChanged(const QString& peerUserId, bool verified);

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

private slots:
    /**
     * @brief Verifies a fetched bundle and starts the handshake.
     * @param userId The bundle's owner.
     * @param dhPublicKey Their X25519 identity key.
     * @param signPublicKey Their Ed25519 identity key.
     * @param spkPublicKey Their signed prekey.
     * @param spkSignature Their signature over that prekey.
     * @param spkKeyId The signed prekey's id.
     * @param hasOpk Whether a one-time prekey came with it.
     * @param opkPublicKey The one-time prekey, if any.
     * @param opkKeyId The one-time prekey's id, if any.
     * @param timestampMs When the server assembled the bundle.
     * @param serverSignature The server's signature over the bundle.
     */
    void onPrekeyBundleReceived(const QString& userId, const QByteArray& dhPublicKey,
                                 const QByteArray& signPublicKey, const QByteArray& spkPublicKey,
                                 const QByteArray& spkSignature, qint64 spkKeyId,
                                 bool hasOpk, const QByteArray& opkPublicKey, qint64 opkKeyId,
                                 qint64 timestampMs, const QByteArray& serverSignature);

    /**
     * @brief Reports a bundle the server would not supply.
     * @param userId The user it was asked for.
     * @param error Why it was refused.
     */
    void onPrekeyBundleFailed(const QString& userId, const QString& error);

    /**
     * @brief Holds an incoming request and asks the user about it.
     * @param fromUserId Who sent it.
     * @param ephemeralPublicKey Their X3DH ephemeral key.
     * @param spkKeyId Which of our signed prekeys they used.
     * @param hasOpk Whether they used a one-time prekey.
     * @param opkKeyId Which one-time prekey, if any.
     * @param ephemeral Whether they asked for no history.
     */
    void onDmRequestReceived(const QString& fromUserId, const QByteArray& ephemeralPublicKey,
                              qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral);

    /**
     * @brief Checks a peer's identity keys before completing a handshake.
     * @param userId The identity's owner.
     * @param dhPublicKey Their X25519 identity key.
     * @param signPublicKey Their Ed25519 identity key.
     * @param timestampMs When the server assembled the response.
     * @param serverSignature The server's signature over it.
     */
    void onDmIdentityReceived(const QString& userId, const QByteArray& dhPublicKey,
                               const QByteArray& signPublicKey, qint64 timestampMs,
                               const QByteArray& serverSignature);

    /**
     * @brief Reports an identity the server would not supply.
     * @param userId The user it was asked for.
     * @param error Why it was refused.
     */
    void onDmIdentityFailed(const QString& userId, const QString& error);

    /**
     * @brief Completes a handshake the peer has accepted.
     * @param fromUserId The peer who accepted.
     */
    void onDmRequestAccepted(const QString& fromUserId);

    /**
     * @brief Drops a request the peer refused.
     * @param fromUserId The peer who refused.
     * @param reason "KEYS" when their device could not answer it; empty when they declined.
     */
    void onDmRequestRejected(const QString& fromUserId, const QString& reason);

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
     * @brief A party on this server, as the safety number names them.
     * @param userId Their id here, as it arrived.
     */
    crypto::DmAddress here(const QString& userId) const;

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
};

} // namespace synapsys::controller