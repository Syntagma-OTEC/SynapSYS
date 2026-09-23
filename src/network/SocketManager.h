/**
 * @file SocketManager.h
 * @brief Declares the SocketManager class responsible for network communication.
 * @author SashexSRB
 */

#pragma once

#include <QTcpSocket>
#include <QObject>
#include <QList>
#include <QTimer>

#include "PrekeyService.h"
#include "src/controllers/MessageController.h"
#include "src/network/SecureLayer.h"
#include "src/network/SecureProtocol.h"
#include "src/network/ServerTrustStore.h"
#include "src/utils/DmRatchet.h"

using synapsys::controller::MessageController;
using synapsys::network::SecureLayer;
using synapsys::network::ServerTrustStore;
using synapsys::model::Message;

namespace synapsys::network {

    enum class PostHandshakeAction {
        None,
        Login,
        Register,
        BackupCodeRecovery,
        SeedPhraseRecovery
    };

    class SocketManager : public QObject {
        Q_OBJECT
    public:
        explicit SocketManager(MessageController* messageController, QObject* parent);

        ~SocketManager();

        void sendLogin(const QString& username, const QString& passwordHash);
        void sendRegister(const QString& username, const QString& passwordHash);
        void sendSecureRequest(quint32 magic, const QByteArray& plainBody, quint8 layerFlags = LAYER_AEAD);

        /**
         * @param serverId Stable identifier for the saved-server entry (e.g. "host:port"),
         *                 used as the key into the local trust store.
         */
        void connectAndAuthenticate(const QString& serverId, const QString& host, quint16 port,
                             PostHandshakeAction action,
                             const QString& username = {}, const QString& passwordHash = {},
                             const QString& inviteCode = {});

        void disconnectFromServer();
        void sendMessage(const Message& msg);
        void sendUpdateProfile(
            const QString& userId,
            const QString& username,
            const QString& currentHash,
            const QString& newHash,
            const QString& email,
            const QString& base64Image
        );
        bool isConnected() const;
        bool ensureConnected() const;

        void sendBackupCodeRecovery(
            const QString& accountId,
            const QString& code,
            const QString& newPasswordHash
        );

        void sendSeedPhraseRecoveryRequest(
            const QString& accountId,
            const QString& username,
            const QStringList& phrase,
            const QString& newPasswordHash
        );

        void sendUserManagementAction(const QString& action, const QString& userId);

        /**
         * Call after the user has seen the fingerprint shown by
         * newServerIdentityDiscovered and decided whether to trust it.
         */
        void confirmNewServerIdentity(bool trust);

        void forgetServerIdentity(const QString& serverId);

        void sendTypingStatus(const QString& channelId, bool isTyping);

        void uploadDmPublicKey(const QString& publicKeyHex);

        void uploadDmIdentityKeys(const QString& dhPublicKeyHex, const QByteArray& signPublicKey);
        void uploadPrekeys(const PrekeyService::SignedPrekey& spk, const QVector<PrekeyService::OneTimePrekey>& opks);
        void requestPrekeyBundle(const QString& userId);
        void requestDmIdentity(const QString& userId);

        /**
         * @brief Fetches the avatar images behind @p hashes.
         *
         * The roster names avatars by content hash; this asks for the ones the
         * local store has never held. Batched, because a first login on a
         * fresh install needs every one of them at once.
         *
         * Capped at kMaxAvatarRequest per call, which mirrors the limit the
         * server enforces - sending more would simply have the remainder
         * silently dropped, and the next roster asks for them again.
         */
        void requestAvatars(const QStringList& hashes);

        void sendDmMessage(const QString& toUserId, const QByteArray& ciphertext, const QByteArray& nonce,
            qint64 timestampMs, const crypto::DmRatchet::Header& header);
        void sendDmMailboxPreference(bool enabled);

        void sendDmRequest(const QString& toUserId, const QByteArray& ephemeralPublicKey,
                    qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral);
        void sendDmRequestAccept(const QString& toUserId);
        void sendDmRequestReject(const QString& toUserId);
        void sendDmSessionEnd(const QString& toUserId);
        void sendDmMessageEdit(const QString& toUserId, const QString& messageId,
                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs,
                const crypto::DmRatchet::Header& header);
        void sendDmMessageDelete(const QString& toUserId, const QString& messageId);

        /**
         * @brief Asks the server for a fresh set of backup codes.
         *
         * Requires an authenticated connection - unlike recovery, which runs
         * before login, this is account self-service. No payload: the account
         * is whichever one this connection is logged in as.
         */
        void sendBackupCodeRegenerate();


        QByteArray currentServerIdentityKey() const;
    signals:
        void registrationComplete(
            const User& user,
            const QString& accountId,
            const QStringList& backupCodes,
            const QStringList& mnemonic
        );

        void serverUnreachable(const QString &message);

        /** First-ever connection to this saved server. Show the fingerprint and ask the user to confirm. */
        void newServerIdentityDiscovered(const QString& serverId, const QString& serverName, const QString& fingerprint);

        /** A previously trusted server presented a different identity key. Connection is already aborted. */
        void serverIdentityChanged(const QString& serverId, const QString& oldFingerprint, const QString& newFingerprint);

        void serverIconUpdated(const QString& serverId, const QString& iconBase64);

        void prekeyCountReceived(int count);

        /**
         * @brief A retry is scheduled. @p seconds is how long until it starts.
         *
         * Emitted before each wait, so the UI can say what is happening rather
         * than looking frozen.
         */
        void reconnecting(int attempt, int maxAttempts, int seconds);

        /** @brief The session is back: connected, handshaken and logged in again. */
        void reconnected();

        /** @brief Out of attempts. The session is over and the user has to log in again. */
        void reconnectAbandoned();

    private:
        void finishHandshake(const QByteArray& serverEphemeralPub);

        /**
         * @brief Everything connectAndAuthenticate does, minus disarming the retry.
         *
         * The public entry point treats a call as the user choosing where to
         * connect, and so cancels any reconnect in flight. A retry has to reuse
         * the same machinery without that, which is the only difference.
         */
        void beginConnection(const QString& serverId, const QString& host, quint16 port,
                             PostHandshakeAction action,
                             const QString& username, const QString& passwordHash,
                             const QString& inviteCode);

        /** @brief Closes and forgets the socket, leaving the retry state alone. */
        void teardownSocket();

        /** @brief Called when a login succeeds; starts, or completes, a retry cycle. */
        void onLoginSucceeded();

        /**
         * @brief Queues the next attempt, backing off further each time.
         *
         * A failed connection can produce both errorOccurred and disconnected,
         * so this is a no-op while a retry is already queued - otherwise one
         * drop would consume two steps of the backoff.
         */
        void scheduleReconnect();

        void attemptReconnect();

        /**
         * @brief Stops retrying and forgets the credentials that made it possible.
         *
         * Called when the user logs out or picks another server, and when the
         * server kicks, bans or deletes the account - all cases where coming
         * back would be wrong rather than merely futile.
         */
        void disarmReconnect();

        /**
         * @brief Whether a dropped socket should be retried rather than reported.
         *
         * Only true between a successful login and an intentional disconnect.
         * A drop before login is a failure to connect and is reported as one.
         */
        bool reconnectArmed_ = false;

        /** @brief True from the first retry until the next successful login. */
        bool reconnecting_ = false;

        int     reconnectAttempt_ = 0;
        QTimer* reconnectTimer_   = nullptr;

        /**
         * @brief The credentials a retry logs back in with.
         *
         * A password-equivalent held for the life of the session, which is what
         * reconnecting without prompting costs: the server has no session token
         * to present instead. Zeroed the moment retrying is disarmed.
         */
        QString sessionUsername_;
        QString sessionPasswordHash_;

        static constexpr int kMaxReconnectAttempts = 5;
        static constexpr int kBaseReconnectMs      = 1000;
        static constexpr int kMaxReconnectMs       = 30000;

        QString pendingBackupAccountId;
        QString pendingBackupCode;
        QString pendingBackupNewPassword;

        QString    pendingRecoveryAccountId;
        QString    pendingRecoveryNewPassword;
        QByteArray pendingRecoveryPrivKey;

        QStringList pendingMnemonic;

        PostHandshakeAction pendingAction = PostHandshakeAction::None;
        bool handshakeCompleted = false;

        QString pendingUsername;
        QString pendingPasswordHash;

        QString pendingInviteCode;

        QString currentHost;
        quint16 currentPort = 0;

        SecureLayer* secureLayer = nullptr;
        bool sessionReady = false;

        QByteArray rxBuffer;


        /**
         * @brief One decrypted frame waiting to be handed to MessageController.
         */
        struct PendingFrame {
            quint32    magic;
            QByteArray body;
        };

        /**
         * @brief Frames decoded but not yet dispatched.
         *
         * Nothing is dispatched from inside the readyRead handler, and that is
         * the whole point rather than a style preference. QIODevice does not
         * re-emit readyRead while a slot connected to it has re-entered the
         * event loop, and QDialog::exec() does exactly that - so a handler that
         * opens a modal used to stop the client reading the socket entirely
         * until an unrelated packet happened to wake it up. Queueing here and
         * draining on the next turn of the event loop means readyRead always
         * returns promptly and a dialog can stay open as long as it likes.
         */
        QList<PendingFrame> pendingFrames_;

        /** @brief A drain is already posted; do not post a second. */
        bool drainScheduled_ = false;

        /** @brief A drain is running; see drainPendingFrames(). */
        bool draining_ = false;

        /** @brief Queues a decoded frame and schedules a drain if needed. */
        void queueFrame(quint32 magic, const QByteArray& body);

        /** @brief Hands queued frames to MessageController, in order. */
        void drainPendingFrames();

        ServerTrustStore trustStore;
        QString currentServerId;
        QByteArray clientNonce;
        QByteArray pendingServerEphemeralPub;
        QByteArray pendingServerIdentityKey;
        QString pendingServerName;
        QByteArray pendingIconBytes;

        QTcpSocket* socket;
        MessageController* messageController;
    };
}