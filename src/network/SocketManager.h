/**
 * @file SocketManager.h
 * @brief The client's one connection to a server: handshake, framing, reconnect.
 * @author SashexSRB
 *
 * Owns the socket, the SecureLayer that encrypts everything on it, and every
 * request the client can make. Incoming frames are decrypted here and handed
 * to MessageController, which decides what they mean.
 */

#pragma once

#include <optional>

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

    /** @brief What to do once the handshake completes. */
    enum class PostHandshakeAction {
        None,               ///< Nothing; the caller only wanted a session.
        Login,              ///< Log in with the credentials supplied.
        Register,           ///< Register a new account.
        BackupCodeRecovery, ///< Recover the account with a backup code.
        SeedPhraseRecovery  ///< Recover the account with the seed phrase.
    };

    /**
     * @class SocketManager
     * @brief Connects to a server, keeps the session alive, and sends every request.
     */
    class SocketManager : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the manager and wires it to the controller.
         * @param messageController Where decrypted frames are delivered.
         * @param parent Qt parent object.
         */
        explicit SocketManager(MessageController* messageController, QObject* parent);

        /** @brief Closes the socket and wipes the session keys. */
        ~SocketManager();

        /**
         * @brief Sends a login request.
         * @param username The account name.
         * @param passwordHash The SHA-256 of the password.
         */
        void sendLogin(const QString& username, const QString& passwordHash);

        /**
         * @brief Sends a registration request.
         * @param username The account name to claim.
         * @param passwordHash The SHA-256 of the password.
         */
        void sendRegister(const QString& username, const QString& passwordHash);

        /**
         * @brief Encrypts a body and writes it as one frame.
         * @param magic The protocol identifier for the frame.
         * @param plainBody The body to encrypt.
         * @param layerFlags Which encryption layers to mark the frame with.
         */
        void sendSecureRequest(quint32 magic, const QByteArray& plainBody, quint8 layerFlags = LAYER_AEAD);

        /**
         * @brief Encrypts a body that is already an object and writes it as one frame.
         *
         * For large bodies, such as attachment chunks, which would otherwise be
         * serialised, parsed and serialised again. Unlike sendSecureRequest(), a
         * refused send is only reported to the caller.
         *
         * @param magic The protocol identifier for the frame.
         * @param body The body to encrypt.
         * @return false if there is no session to send it on.
         */
        bool sendRequest(quint32 magic, const QJsonObject& body);

        /**
         * @brief Connects, runs the handshake, and then does @p action.
         * @param serverId Stable identifier for the saved-server entry, and the
         *                 key into the local trust store.
         * @param host Hostname or address to connect to.
         * @param port Port to connect to.
         * @param action What to do once the handshake completes.
         * @param username The account name, if @p action needs one.
         * @param passwordHash The SHA-256 of the password, if @p action needs one.
         * @param inviteCode The invite code, if registration needs one.
         */
        void connectAndAuthenticate(const QString& serverId, const QString& host, quint16 port,
                             PostHandshakeAction action,
                             const QString& username = {}, const QString& passwordHash = {},
                             const QString& inviteCode = {});

        /** @brief Closes the connection on purpose and stops retrying. */
        void disconnectFromServer();

        /**
         * @brief Sends a channel message.
         * @param msg The message to send.
         * @param attachmentIds The uploads its text names, listed in clear so the
         *        server keeps them for as long as the message.
         */
        void sendMessage(const Message& msg, const QStringList& attachmentIds = {});

        /**
         * @brief Sends a profile update.
         * @param userId The account being updated.
         * @param username The new display name.
         * @param currentHash The SHA-256 of the current password.
         * @param newHash The SHA-256 of the new password, empty to keep it.
         * @param email The new email address.
         * @param base64Image The new avatar, empty to keep the current one.
         * @param bio The new bio, or nothing to leave it; empty clears it.
         * @param bannerBase64 The new banner, empty to keep the current one.
         * @param clearBanner true to remove the banner.
         * @param customStatus The new custom status, or nothing to leave it; empty clears it.
         */
        void sendUpdateProfile(
            const QString& userId,
            const QString& username,
            const QString& currentHash,
            const QString& newHash,
            const QString& email,
            const QString& base64Image,
            const std::optional<QString>& bio = std::nullopt,
            const QString& bannerBase64 = {},
            bool clearBanner = false,
            const std::optional<QString>& customStatus = std::nullopt);

        /**
         * @brief Whether the socket is open.
         * @return true if connected.
         */
        bool isConnected() const;

        /**
         * @brief Sends a backup-code recovery request.
         * @param accountId The account to recover.
         * @param code The backup code the user supplied.
         * @param newPasswordHash The SHA-256 of the new password.
         */
        void sendBackupCodeRecovery(
            const QString& accountId,
            const QString& code,
            const QString& newPasswordHash
        );

        /**
         * @brief Starts seed-phrase recovery by asking for a challenge.
         * @param accountId The account to recover.
         * @param phrase The seed phrase, used to sign the challenge when it arrives.
         * @param newPasswordHash The SHA-256 of the new password.
         */
        void sendSeedPhraseRecoveryRequest(
            const QString& accountId,
            const QStringList& phrase,
            const QString& newPasswordHash
        );

        /**
         * @brief Sends a moderation or administration action.
         * @param action What to do: kick, ban, unban, delete, add_role or remove_role.
         * @param userId The account to act on.
         * @param roleId The role, for add_role and remove_role.
         */
        void sendUserManagementAction(const QString& action, const QString& userId, const QString& roleId = {});

        /**
         * @brief Sends a role change: create, update, delete or reorder.
         * @param body The request as the server reads it: action plus the fields it takes.
         */
        void sendRoleManage(const QJsonObject& body);

        /**
         * @brief Asks for a fresh single-use invite code.
         * @param hours How long it should be redeemable for.
         */
        void sendInviteCreate(int hours);

        /**
         * @brief Asks for a page of the audit log.
         * @param query {ref, limit, group?, actorId?, before?}; see MAGIC_AUDIT_LOG_REQUEST.
         */
        void sendAuditLogRequest(const QJsonObject& query);

        /**
         * @brief Answers the prompt raised by newServerIdentityDiscovered().
         * @param trust true to pin the key and continue, false to abort.
         */
        void confirmNewServerIdentity(bool trust);

        /**
         * @brief Drops a server's pinned identity key.
         * @param serverId The saved-server entry's identifier.
         */
        void forgetServerIdentity(const QString& serverId);

        /**
         * @brief Tells the server whether the user is typing.
         * @param channelId The channel being typed in.
         * @param isTyping true when typing starts, false when it stops.
         */
        void sendTypingStatus(const QString& channelId, bool isTyping);

        /**
         * @brief Uploads this account's DM public key.
         * @param publicKeyHex The X25519 public key, hex encoded.
         */
        void uploadDmPublicKey(const QString& publicKeyHex);

        /**
         * @brief Uploads both halves of this account's DM identity.
         * @param dhPublicKeyHex The X25519 public key, hex encoded.
         * @param signPublicKey The Ed25519 public key.
         */
        void uploadDmIdentityKeys(const QString& dhPublicKeyHex, const QByteArray& signPublicKey);

        /**
         * @brief Publishes this account's prekeys.
         * @param spk The signed prekey.
         * @param opks The one-time prekeys to add to the pool.
         */
        void uploadPrekeys(const PrekeyService::SignedPrekey& spk, const QVector<PrekeyService::OneTimePrekey>& opks);

        /**
         * @brief Asks for another user's prekey bundle.
         * @param userId The user to fetch for.
         */
        void requestPrekeyBundle(const QString& userId);

        /**
         * @brief Asks for another user's DM identity keys.
         * @param userId The user to fetch for.
         */
        void requestDmIdentity(const QString& userId);

        /**
         * @brief Fetches the avatar images behind a list of hashes.
         *
         * Capped at the same batch limit the server enforces; anything beyond
         * it would be dropped and asked for again on the next roster.
         *
         * @param hashes The content hashes the local store does not hold.
         */
        void requestAvatars(const QStringList& hashes);

        /**
         * @brief Whether a login has succeeded on this connection.
         *
         * Registration leaves the connection open but unauthenticated, so
         * anything the server guards behind a login has to wait for this.
         */
        bool loggedIn_ = false;

        /**
         * @brief Sends one sealed direct message.
         * @param toUserId The recipient.
         * @param ciphertext The sealed text.
         * @param nonce The nonce it was sealed with.
         * @param timestampMs The send time, bound into the seal.
         * @param header The ratchet header for this message.
         */
        void sendDmMessage(const QString& toUserId, const QByteArray& ciphertext, const QByteArray& nonce,
            qint64 timestampMs, const crypto::DmRatchet::Header& header);

        /**
         * @brief Sets whether the server holds direct messages while offline.
         * @param enabled true to keep the mailbox on.
         */
        void sendDmMailboxPreference(bool enabled);

        /**
         * @brief Asks another user to open a DM session.
         * @param toUserId The user to ask.
         * @param ephemeralPublicKey Our X3DH ephemeral key.
         * @param spkKeyId The signed prekey of theirs we used.
         * @param hasOpk Whether a one-time prekey was used.
         * @param opkKeyId The one-time prekey used, if any.
         * @param ephemeral true if the conversation should keep no history.
         */
        void sendDmRequest(const QString& toUserId, const QByteArray& ephemeralPublicKey,
                    qint64 spkKeyId, bool hasOpk, qint64 opkKeyId, bool ephemeral);

        /**
         * @brief Accepts an incoming DM request.
         * @param toUserId The user who asked.
         */
        void sendDmRequestAccept(const QString& toUserId);

        /**
         * @brief Rejects an incoming DM request.
         * @param toUserId The user who asked.
         */
        void sendDmRequestReject(const QString& toUserId);

        /**
         * @brief Closes a DM session.
         * @param toUserId The other participant.
         */
        void sendDmSessionEnd(const QString& toUserId);

        /**
         * @brief Sends the new text of an edited direct message.
         * @param toUserId The recipient.
         * @param messageId The message being edited.
         * @param ciphertext The newly sealed text.
         * @param nonce The nonce it was sealed with.
         * @param timestampMs The edit time, bound into the seal.
         * @param header The ratchet header for this message.
         */
        void sendDmMessageEdit(const QString& toUserId, const QString& messageId,
                const QByteArray& ciphertext, const QByteArray& nonce, qint64 timestampMs,
                const crypto::DmRatchet::Header& header);

        /**
         * @brief Deletes a direct message for both sides.
         * @param toUserId The recipient.
         * @param messageId The message to delete.
         */
        void sendDmMessageDelete(const QString& toUserId, const QString& messageId);

        /**
         * @brief Asks the server for a fresh set of backup codes.
         *
         * Account self-service: the server wants the current password with
         * it, since a backup code is one, so a session alone cannot mint one.
         *
         * @param currentHash The SHA-256 of the current password.
         */
        void sendBackupCodeRegenerate(const QString& currentHash);

        /**
         * @brief Asks the server to delete this account.
         *
         * Taken on the current password like the other requests that cannot
         * be undone. The answer is MAGIC_ACCOUNT_DELETE_RESPONSE; after a
         * success the session is logged out.
         *
         * @param currentHash The SHA-256 of the current password.
         * @param removeMessages Whether the account's channel messages go too.
         * @param removeMetadata Whether nothing may be kept that names it.
         */
        void sendAccountDelete(const QString& currentHash, bool removeMessages, bool removeMetadata);

        /**
         * @brief Gives the account a new seed phrase and a fresh set of backup codes.
         *
         * Generates the phrase and a random salt here, derives the recovery
         * keypair, and sends the public half with the salt. The server checks
         * the password, stores both, and answers with new backup codes; the
         * phrase is then emitted with them through recoveryProvisioned().
         * The owner account the server creates on its first run has neither
         * until this runs; any account can use it to replace its phrase.
         *
         * @param currentHash The SHA-256 of the current password.
         */
        void sendRecoveryProvision(const QString& currentHash);

        /**
         * @brief The identity key of the server currently connected to.
         * @return The key, or an empty array if there is no session.
         */
        QByteArray currentServerIdentityKey() const;

        /** @return The saved-server entry of the current or last connection. */
        const QString& connectedServerId() const { return currentServerId; }
    signals:
        /**
         * @brief A registration completed and the account exists.
         * @param user The new account.
         * @param accountId The user-facing account id.
         * @param backupCodes The plaintext backup codes, shown once.
         * @param mnemonic The seed phrase, shown once.
         */
        void registrationComplete(
            const User& user,
            const QString& accountId,
            const QStringList& backupCodes,
            const QStringList& mnemonic
        );

        /**
         * @brief A new seed phrase and backup codes are in force for this account.
         * @param backupCodes The plaintext backup codes, shown once.
         * @param mnemonic The seed phrase, shown once.
         */
        void recoveryProvisioned(const QStringList& backupCodes, const QStringList& mnemonic);

        /**
         * @brief The server could not be reached, or dropped before login.
         * @param message What to show the user.
         */
        void serverUnreachable(const QString &message);

        /**
         * @brief First-ever connection to this saved server.
         *
         * Show the fingerprint and call confirmNewServerIdentity() with the
         * user's answer; the handshake is waiting on it.
         *
         * @param serverId The saved-server entry's identifier.
         * @param serverName The name the server announced.
         * @param fingerprint The identity key, formatted for comparison.
         */
        void newServerIdentityDiscovered(const QString& serverId, const QString& serverName, const QString& fingerprint);

        /**
         * @brief A trusted server presented a different identity key.
         *
         * The connection is already aborted by the time this is emitted.
         *
         * @param serverId The saved-server entry's identifier.
         * @param oldFingerprint The pinned key.
         * @param newFingerprint The key just presented.
         */
        void serverIdentityChanged(const QString& serverId, const QString& oldFingerprint, const QString& newFingerprint);

        /**
         * @brief The server announced an icon for its saved entry.
         * @param serverId The saved-server entry's identifier.
         * @param iconBase64 The icon as base64.
         */
        void serverIconUpdated(const QString& serverId, const QString& iconBase64);

        /**
         * @brief The server reported how many one-time prekeys are left.
         * @param count Prekeys remaining in the pool.
         */
        void prekeyCountReceived(int count);

        /**
         * @brief A retry is scheduled.
         *
         * Emitted before each wait, so the UI can say what is happening rather
         * than looking frozen.
         *
         * @param attempt Which attempt is about to be made, counting from one.
         * @param maxAttempts How many will be made in total.
         * @param seconds How long until this one starts.
         */
        void reconnecting(int attempt, int maxAttempts, int seconds);

        /** @brief The session is back: connected, handshaken and logged in again. */
        void reconnected();

        /** @brief Out of attempts. The session is over and the user has to log in again. */
        void reconnectAbandoned();

    private:
        /**
         * @brief Completes the handshake once the server's ephemeral key arrives.
         * @param serverEphemeralPub The server's X25519 public key.
         */
        void finishHandshake(const QByteArray& serverEphemeralPub);

        /**
         * @brief Everything connectAndAuthenticate does, minus disarming the retry.
         *
         * A retry reuses this so it does not cancel itself.
         *
         * @param serverId The saved-server entry's identifier.
         * @param host Hostname or address to connect to.
         * @param port Port to connect to.
         * @param action What to do once the handshake completes.
         * @param username The account name, if @p action needs one.
         * @param passwordHash The SHA-256 of the password, if @p action needs one.
         * @param inviteCode The invite code, if registration needs one.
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
         * A no-op while a retry is already queued: one drop can raise both
         * errorOccurred and disconnected, which would eat two backoff steps.
         */
        void scheduleReconnect();

        /** @brief Reconnects and logs back in with the stored credentials. */
        void attemptReconnect();

        /**
         * @brief Stops retrying and forgets the credentials that made it possible.
         *
         * Called on logout, on switching servers, and when the account is
         * kicked, banned or deleted.
         */
        void disarmReconnect();

        /**
         * @brief Whether a dropped socket should be retried rather than reported.
         *
         * Only true between a successful login and an intentional disconnect.
         */
        bool reconnectArmed_ = false;

        /** @brief True from the first retry until the next successful login. */
        bool reconnecting_ = false;

        /** @brief How many retries have been made in this cycle. */
        int     reconnectAttempt_ = 0;

        /** @brief Fires the next retry after its backoff. */
        QTimer* reconnectTimer_   = nullptr;

        /**
         * @brief The account name a retry logs back in with.
         *
         * Zeroed the moment retrying is disarmed.
         */
        QString sessionUsername_;

        /**
         * @brief The password hash a retry logs back in with.
         *
         * A password equivalent held for the life of the session, which is what
         * reconnecting without prompting costs. Zeroed along with the username.
         */
        QString sessionPasswordHash_;

        /** @brief How many retries are made before giving up. */
        static constexpr int kMaxReconnectAttempts = 5;

        /** @brief Wait before the first retry, in milliseconds. */
        static constexpr int kBaseReconnectMs      = 1000;

        /** @brief Ceiling on the backoff, in milliseconds. */
        static constexpr int kMaxReconnectMs       = 30000;

        /** @brief Account being recovered, held until the handshake completes. */
        QString pendingBackupAccountId;

        /** @brief Backup code supplied for that recovery. */
        QString pendingBackupCode;

        /** @brief New password hash for that recovery. */
        QString pendingBackupNewPassword;

        /** @brief Account being recovered by seed phrase. */
        QString    pendingRecoveryAccountId;

        /** @brief New password hash for the seed-phrase recovery. */
        QString    pendingRecoveryNewPassword;

        /** @brief Key derived from the seed phrase, used to sign the challenge. */
        QByteArray pendingRecoveryPrivKey;

        /** @brief The phrase to derive the recovery key from once the challenge brings its salt. */
        QStringList pendingRecoveryPhrase;

        /** @brief Seed phrase generated during registration, shown once it succeeds. */
        QStringList pendingMnemonic;

        /** @brief What to do once the handshake completes. */
        PostHandshakeAction pendingAction = PostHandshakeAction::None;

        /** @brief True once the session key is agreed. */
        bool handshakeCompleted = false;

        /** @brief Account name held until the handshake completes. */
        QString pendingUsername;

        /** @brief Password hash held until the handshake completes. */
        QString pendingPasswordHash;

        /** @brief Invite code held until the handshake completes. */
        QString pendingInviteCode;

        /** @brief Host of the current or most recent connection. */
        QString currentHost;

        /** @brief Port of the current or most recent connection. */
        quint16 currentPort = 0;

        /** @brief Session crypto for this connection, null when there is none. */
        SecureLayer* secureLayer = nullptr;

        /** @brief True once requests may be sent. */
        bool sessionReady = false;

        /** @brief Bytes read from the socket but not yet a complete frame. */
        QByteArray rxBuffer;


        /**
         * @struct PendingFrame
         * @brief One decrypted frame waiting to be handed to MessageController.
         */
        struct PendingFrame {
            quint32    magic; ///< The frame's protocol identifier.
            QByteArray body;  ///< Its decrypted body.
        };

        /**
         * @brief Frames decoded but not yet dispatched.
         *
         * Nothing is dispatched from inside the readyRead handler on purpose.
         * QIODevice does not re-emit readyRead while a slot connected to it has
         * re-entered the event loop, which QDialog::exec() does, so a handler
         * that opened a modal used to stop the client reading the socket.
         */
        QList<PendingFrame> pendingFrames_;

        /** @brief A drain is already posted; do not post a second. */
        bool drainScheduled_ = false;

        /** @brief A drain is running; see drainPendingFrames(). */
        bool draining_ = false;

        /**
         * @brief Queues a decoded frame and schedules a drain if needed.
         * @param magic The frame's protocol identifier.
         * @param body Its decrypted body.
         */
        void queueFrame(quint32 magic, const QByteArray& body);

        /** @brief Hands queued frames to MessageController, in order. */
        void drainPendingFrames();

        /** @brief Pinned identity keys of every saved server. */
        ServerTrustStore trustStore;

        /** @brief Identifier of the server being connected to. */
        QString currentServerId;

        /** @brief Our handshake nonce, checked against the server's reply. */
        QByteArray clientNonce;

        /** @brief The server's ephemeral key, held while the user confirms its identity. */
        QByteArray pendingServerEphemeralPub;

        /** @brief The server's identity key, held while the user confirms it. */
        QByteArray pendingServerIdentityKey;

        /** @brief The name the server announced during the handshake. */
        QString pendingServerName;

        /** @brief The icon the server announced during the handshake. */
        QByteArray pendingIconBytes;

        /** @brief The socket itself, null when disconnected. */
        QTcpSocket* socket;

        /** @brief Where decrypted frames are delivered. */
        MessageController* messageController;
    };
}
