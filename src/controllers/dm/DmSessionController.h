/**
 * @file DmSessionController.h
 * @brief Owns DM handshake lifecycle: requests, accept/reject/end.
 * @author SashexSRB
 *
 * Responsibility: X3DH handshake initiation/completion, the DM request/accept/
 * reject/end protocol messages, and the DmSessionStore (session key) file on
 * disk. Message content and conversation-list/view state live in
 * DmMessageController / DmConversationController respectively.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QByteArray>
#include <QHash>

#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/components/models/DmConversationsModel.h"

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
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
    struct PendingIncomingDmRequest {
        QByteArray ephemeralPublicKey;
        qint64 spkKeyId = 0;
        bool hasOpk = false;
        qint64 opkKeyId = 0;
        bool ephemeral = false;
    };

    struct PendingOutgoingDmRequest {
        QByteArray sessionKey;   // already computed via initiateHandshake, held until accept confirms

        /**
         * @brief The peer's signed prekey, kept for the ratchet's first step.
         *
         * An initiator has to address its first message to some ratchet key of
         * theirs, and before they have said anything the signed prekey is the
         * only one it can know. Held here rather than re-fetched, because by
         * the time the accept arrives the bundle is long gone.
         */
        QByteArray peerSpkPublicKey;

        bool ephemeral = false;
    };

    explicit DmSessionController(
        session::ClientSession* session,
        MessageController*      messageController,
        UiController*           uiController,
        network::SocketManager* socketManager,
        IDmKeyStore*            keyStore,
        ui::IUserPrompts*       prompts,
        Ui::MainWindow*         ui,
        QObject*                parent = nullptr
    );

    /** @brief Connects to MessageController's and the DM view's session-relevant signals. Call once. */
    void connectSignals();

public slots:
    /**
     * @brief Entry point from the users list "Send Direct Message" action.
     *
     * If a session or an in-flight request already exists for this peer, just
     * asks to open that conversation. Otherwise prompts for ephemeral/normal
     * and starts a new request. @p username is not currently used — the
     * dialog re-derives the display name from the roster, matching the prior
     * AppController behaviour.
     */
    void requestStartDm(const QString& userId, const QString& username);

    void startDmRequest(const QString& targetUserId, bool ephemeral);
    void endDmSession(const QString& peerUserId);

    /** @brief Scrubs and drops all in-flight handshake state. Call on logout/disconnect. */
    void clearPendingRequests();

signals:
    /** @brief The verified state for a conversation changed; update its row. */
    void conversationVerifiedChanged(const QString& peerUserId, bool verified);

    /** @brief A conversation row should be created/updated in the conversation list. */
    void conversationUpsertRequested(const QString& peerUserId, const QString& displayName,
                                      DmConversationsModel::SessionState state, bool ephemeral);

    /** @brief An existing conversation row's session state changed (e.g. Pending -> Active). */
    void conversationSessionStateChanged(const QString& peerUserId, DmConversationsModel::SessionState state);

    /**
     * @brief The conversation should be removed and, if it's the one currently on
     *        screen, the view should fall back to a channel.
     */
    void conversationRemoved(const QString& peerUserId);

    /**
     * @brief The conversation should be removed and, if it's the one currently on
     *        screen, the view should just go blank — no channel fallback.
     *        Used only when our own outgoing request gets rejected.
     */
    void conversationDismissed(const QString& peerUserId);

    /** @brief Ask the view to switch to this peer's conversation. */
    void conversationOpenRequested(const QString& peerUserId);

    /** @brief A session (new or accepted) is now usable for @p peerUserId. */
    void dmSessionEstablished(const QString& peerUserId, bool ephemeral);

private slots:
    void onPrekeyBundleReceived(const QString& userId, const QByteArray& dhPublicKey,
                                 const QByteArray& signPublicKey, const QByteArray& spkPublicKey,
                                 const QByteArray& spkSignature, qint64 spkKeyId,
                                 bool hasOpk, const QByteArray& opkPublicKey, qint64 opkKeyId,
                                 qint64 timestampMs, const QByteArray& serverSignature);
    void onPrekeyBundleFailed(const QString& userId, const QString& error);
    void onDmRequestReceived(const QString& fromUserId, const QByteArray& ephemeralPublicKey,
                              qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral);
    void onDmIdentityReceived(const QString& userId, const QByteArray& dhPublicKey,
                               const QByteArray& signPublicKey, qint64 timestampMs,
                               const QByteArray& serverSignature);
    void onDmIdentityFailed(const QString& userId, const QString& error);
    void onDmRequestAccepted(const QString& fromUserId);
    void onDmRequestRejected(const QString& fromUserId);
    void onDmSessionEndedByPeer(const QString& fromUserId);

private:
    session::ClientSession* session_;
    MessageController*      messageController_;
    UiController*           uiController_;
    network::SocketManager* socketManager_;
    IDmKeyStore*            keyStore_;
    ui::IUserPrompts*       prompts_;
    Ui::MainWindow*         ui_;

    QHash<QString, PendingIncomingDmRequest> pendingIncomingDmRequests_;
    QHash<QString, PendingOutgoingDmRequest> pendingOutgoingDmRequests_;

    QString usernameForUserId(const QString& userId) const;

    /**
     * @brief Pins a peer's DM identity, or asks before accepting a changed one.
     *
     * The server signs every bundle it hands out, so the signature check cannot
     * catch a substitution by the server itself - only noticing that the key
     * differs from last time can. Both bundle paths go through here before any
     * key agreement happens.
     *
     * @return true if the handshake may proceed.
     */
    bool trustPeerIdentity(const QString& userId,
                           const QByteArray& dhPublicKey,
                           const QByteArray& signPublicKey);

    /**
     * @brief Shows the safety number for @p userId and records the answer.
     *
     * Pinning catches a key that changes later; only a human comparing this
     * number over a channel the server does not control catches one that was
     * substituted at first contact.
     */
    void showSafetyNumber(const QString& userId);

    /** @brief Pushes the stored verified state onto the conversation row. */
    void refreshVerifiedBadge(const QString& userId);
};

} // namespace synapsys::controller