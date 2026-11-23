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

#include <functional>
#include <optional>
#include <set>

#include <QTcpSocket>
#include <QObject>
#include <QElapsedTimer>
#include <QList>
#include <QSet>
#include <QTimer>

#include "src/crypto/PrekeyService.h"
#include "src/vault/CodeWraps.h"
#include "src/controllers/chat/MessageController.h"
#include "src/shared/SecureLayer.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/EndpointResolver.h"
#include "src/store/ServerTrustStore.h"
#include "src/crypto/DmRatchet.h"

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
        SeedPhraseRecovery, ///< Recover the account with the seed phrase.
        Probe               ///< Only learn what the server says of itself, then hang up, quietly.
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
         * @brief Sends a registration request.
         *
         * Chooses the account's login salt, derives the credential from the
         * password under this server's key, and makes the backup codes,
         * of which the server is sent only the verifiers.
         *
         * @param username The account name to claim.
         * @param password The password, exactly as typed.
         */
        void sendRegister(const QString& username, const QString& password);

        /**
         * @brief The login credential for @p password on this session's account.
         *
         * For the requests a session makes on the current password: a
         * password change, new backup codes, a new phrase, deleting the account.
         *
         * @param password The password, exactly as typed.
         * @return The credential, or an empty string if there is no session to derive it for.
         */
        QString credentialFor(const QString& password) const;

        /**
         * @brief credentialFor() for each of @p passwords, on a worker thread.
         *
         * Argon2id holds a thread for a good part of a second per password;
         * the window is not held meanwhile.
         *
         * @param passwords The passwords, exactly as typed.
         * @param context The callback runs on its thread, and not once it is destroyed.
         * @param done Called with one credential per password, in order; an
         *        empty one where none could be derived. They are wiped after.
         */
        void credentialsFor(const QStringList& passwords, QObject* context,
                            std::function<void(QStringList)> done) const;

        /**
         * @brief The credential this session logged in with, for remembering the login.
         *
         * While a login is being answered, the one it was made with, so that
         * it does not matter which hears of the answer first.
         *
         * @return It, or an empty string when there is none.
         */
        QString sessionCredential() const { return pendingCredential_.isEmpty() ? sessionPasswordHash_ : pendingCredential_; }

        /**
         * @brief The token this session logs back in with, for remembering the login.
         *
         * Each login hands out the next one, so a remembered login keeps the
         * newest. While a login is being answered, the one it handed out, so
         * that it does not matter which hears of the answer first.
         *
         * @return It, or an empty string when the server hands out none.
         */
        QString sessionResumeToken() const { return issuedResumeToken_.isEmpty() ? sessionResumeToken_ : issuedResumeToken_; }

        /**
         * @brief Whether the last login refused was refused for the moment only.
         *
         * A busy server, an address that has to wait, or sessions the server
         * has not yet seen end: asking again later may work, so what a
         * remembered login holds is kept.
         */
        bool lastLoginRefusalPasses() const { return lastLoginRefusalPasses_; }

        /**
         * @brief Holds the frames received, in order, or lets them go on.
         *
         * For the vault being opened on a worker after a login: what arrives
         * meanwhile is handled once the DM identity is up, as it would have
         * been had the opening run on this thread. The end of the connection
         * lets go of a hold.
         *
         * @param hold true to hold, false to drain what waits.
         */
        void holdFrames(bool hold);

        /**
         * @brief Keeps the frame being handled from being acknowledged until it is let go.
         *
         * Frames that came from the server's mailbox are acknowledged once they
         * are handled, and the server then deletes them. One whose handling
         * waits for the user (a request to talk) is not handled until the
         * user has answered, and a crash before that must not lose it. Called
         * from inside the handler of the frame, before anything is waited for.
         *
         * @return A token for releaseMailboxFrame(); 0 if the frame came from no mailbox.
         */
        quint64 holdMailboxFrame();

        /**
         * @brief The frame held by holdMailboxFrame() is handled now: it may be acknowledged.
         * @param token What holdMailboxFrame() returned; 0 does nothing.
         */
        void releaseMailboxFrame(quint64 token);

        /**
         * @brief Hands a frame kept aside (MessageController's frames waiting for the linked servers, 17g-2) to
         *        @p handle under its own mailbox mark, so a handler's holdMailboxFrame() holds that frame.
         * @param token What holdMailboxFrame() returned when it was kept aside; 0 for a frame from no mailbox.
         * @return Whether a handler held it: then the handler lets it go, and the token must not be released.
         */
        bool replayMailboxFrame(quint64 token, const std::function<void()>& handle);

        /**
         * @brief Says whether the DM identity is open, which decides if mailbox frames count as handled.
         *
         * Without it a message, request or control frame is a no-op, and
         * acknowledging it would have the server delete what was never
         * read. Cleared with the connection.
         *
         * @param open true once the identity is installed.
         */
        void setDmIdentityOpen(bool open) { dmIdentityOpen_ = open; }

        /**
         * @brief Shortens how long a connected server may stay silent before the sign-in is through.
         * @param milliseconds The new wait; for tests, which cannot sit out the real one.
         */
        void setSetupSilenceMs(int milliseconds) { setupTimer_->setInterval(milliseconds); }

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
         * @param password The password as typed, if @p action needs one. It
         *        is turned into the credential once the server has proved
         *        which server it is, and wiped then.
         * @param inviteCode The invite code, if registration needs one.
         */
        void connectAndAuthenticate(const QString& serverId, const QString& host, quint16 port,
                             PostHandshakeAction action,
                             const QString& username = {}, const QString& password = {},
                             const QString& inviteCode = {});

        /**
         * @brief Connects and logs in with a credential derived before, as a remembered login does.
         * @param serverId Stable identifier for the saved-server entry.
         * @param host Hostname or address to connect to.
         * @param port Port to connect to.
         * @param username The account name.
         * @param credential The login credential.
         */
        void connectWithCredential(const QString& serverId, const QString& host, quint16 port,
                                   const QString& username, const QString& credential);

        /**
         * @brief Connects and logs back in with a resume token, as a remembered login does.
         * @param serverId Stable identifier for the saved-server entry.
         * @param host Hostname or address to connect to.
         * @param port Port to connect to.
         * @param username The account name, for the retries that follow.
         * @param token The resume token the last login handed out.
         */
        void connectWithResumeToken(const QString& serverId, const QString& host, quint16 port,
                                    const QString& username, const QString& token);

        /** @brief Closes the connection on purpose and stops retrying. */
        void disconnectFromServer();

        /**
         * @brief Tells the server this session is over, before disconnectFromServer().
         *
         * The server ends the session's chain of resume tokens, so the last
         * one handed out logs nobody back in. For signing out; not for a
         * session whose login is remembered, whose token is still needed.
         */
        void sendLogout();

        /**
         * @brief Issues a new seed phrase and backup codes, if the login said they were due.
         *
         * Due when the account has no recovery key, as after a recovery, and
         * the login was made with the password, whose credential is held for
         * this alone until it is called. Answered by recoveryProvisioned().
         *
         * @return true if the request went out.
         */
        bool provisionRecoveryIfDue();

        /**
         * @brief Sends a channel message.
         * @param msg The message to send.
         * @param attachmentIds The uploads its text names, listed in clear so the
         *        server keeps them for as long as the message.
         * @param forward For a forward (model/Forward.h), what it is a copy of: {messageId}, or {dm: true}.
         */
        void sendMessage(const Message& msg, const QStringList& attachmentIds = {}, const QJsonObject& forward = {});

        /**
         * @brief Sends a profile update.
         * @param userId The account being updated.
         * @param username The new username.
         * @param currentHash The current password's credential; see credentialFor().
         * @param newHash The new password's credential, empty to keep it.
         * @param email The new email address.
         * @param base64Image The new avatar, empty to keep the current one.
         * @param bio The new bio, or nothing to leave it; empty clears it.
         * @param bannerBase64 The new banner, empty to keep the current one.
         * @param clearBanner true to remove the banner.
         * @param customStatus The new custom status, or nothing to leave it; empty clears it.
         * @param displayName The new display name, or nothing to leave it; empty clears it.
         * @param clearAvatar true to remove the picture: one made of the initial stands for it.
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
            const std::optional<QString>& customStatus = std::nullopt,
            const std::optional<QString>& displayName = std::nullopt,
            bool clearAvatar = false);

        /**
         * @brief Whether the socket is open.
         * @return true if connected.
         */
        bool isConnected() const;

        /**
         * @brief Whether the server's Apoptosis Codes are armed, as it said before anyone logs in.
         *
         * Shown on the register screen and in About this server, so members
         * know what typing a code does there. False until a handshake says otherwise.
         */
        bool apoptosisArmed() const { return apoptosisArmed_; }

        /**
         * @brief The signed-in account's Apoptosis Code, as the server last said.
         *
         * {state: "code", "extra" or "none", own, usedMs}; empty before a login.
         */
        QJsonObject apoptosisState() const { return apoptosisState_; }

        /**
         * @brief Whether a credential is held for setting the account's first code.
         *
         * Held from a password login to an account with no code, or from the
         * owner's first password, until the code is set; see sendApoptosisSet().
         */
        bool holdsApoptosisCredential() const { return !apoptosisCredential_.isEmpty(); }

        /**
         * @brief Whether the signed-in account was ever erased by its Apoptosis Code.
         *
         * It then signs in with the password and the used code alike, and this
         * device's vault is under whichever was typed last; see LocalVault::unlock().
         * Never shown: a session that came in with the code is told nothing else of it.
         */
        bool accountErased() const { return accountErased_; }

        /** @brief Holds @p credential for setting the account's first code, as a new password's. */
        void holdApoptosisCredential(const QString& credential);

        /**
         * @brief Keeps a new account's Apoptosis Code for its first sign-in.
         *
         * Registration shows the code after the account is made, before
         * anyone has signed in to it, so the code goes with the first login
         * by password under the same name on this server. Only its
         * credential is kept, in memory: closed before then, the app asks
         * for a code again at that sign-in.
         *
         * @param code The code, generated or chosen.
         * @param own Whether it was chosen.
         */
        void holdFirstLoginCode(const QString& code, bool own);

        /**
         * @brief Sets the signed-in account's Apoptosis Code.
         *
         * Both credentials are derived here, on a worker; answered by apoptosisAnswered().
         *
         * @param password The password as typed, or empty for the credential held; see holdsApoptosisCredential().
         * @param code The code, as typed or generated.
         * @param own Whether it was chosen.
         */
        void sendApoptosisSet(const QString& password, const QString& code, bool own);

        /**
         * @brief Removes the extra sign-in a used code left; answered by apoptosisAnswered().
         * @param password The password as typed.
         */
        void sendApoptosisRemove(const QString& password);

        /**
         * @brief Sends a backup-code recovery request.
         *
         * The server is sent the code's verifier, not the code.
         *
         * @param serverId The saved-server entry the account is on.
         * @param host Its address.
         * @param port Its port.
         * @param code The backup code the user supplied.
         * @param newPassword The new password, exactly as typed.
         */
        void sendBackupCodeRecovery(
            const QString& serverId, const QString& host, quint16 port,
            const QString& accountId,
            const QString& code,
            const QString& newPassword
        );

        /**
         * @brief Starts seed-phrase recovery by asking for a challenge.
         * @param serverId The saved-server entry the account is on.
         * @param host Its address.
         * @param port Its port.
         * @param phrase The seed phrase, used to sign the challenge when it arrives.
         * @param newPassword The new password, exactly as typed.
         */
        void sendSeedPhraseRecoveryRequest(
            const QString& serverId, const QString& host, quint16 port,
            const QString& accountId,
            const QStringList& phrase,
            const QString& newPassword
        );

        /**
         * @brief Sends a moderation or administration action.
         * @param action What to do: kick, ban, unban, delete, add_role or remove_role.
         * @param userId The account to act on.
         * @param roleId The role, for add_role and remove_role.
         */
        void sendUserManagementAction(const QString& action, const QString& userId, const QString& roleId = {});

        /**
         * @brief Times a member out.
         * @param userId Who.
         * @param seconds For how long; the server takes a minute to 28 days.
         * @param reason Why, for the audit log; left out when empty.
         */
        void sendTimeout(const QString& userId, int seconds, const QString& reason);

        /** @brief Pauses or resumes invites: {action: pause, minutes} or {action: resume}. */
        void sendInvitePause(const QJsonObject& body);

        /** @brief Asks whether invites are paused. */
        void sendInvitePauseGet();

        /** @brief Asks for the invite codes still waiting. */
        void sendInviteList();

        /**
         * @brief Sends a request of Server Settings › Plexus.
         * @param magic MAGIC_PLEXUS_LINKS_FETCH, _LINK_ADD, _LINK_REMOVE, _LINK_PAUSE, _LINK_APPROVE or
         *        _SERVER_BLOCK; anything else is not sent.
         * @param body Its payload, as the server reads it.
         */
        void sendPlexusRequest(quint32 magic, const QJsonObject& body);

        /**
         * @brief Sends a Plexus Hub request (0x1D, 17g-5): a member's (list, join, leave, history, members, act,
         *        unsend, avatar) or Settings › Plexus › Hubs' (fetch, new, invite, answer, withdraw, remove-server,
         *        close, may-join, channel). Anything else, and every server-to-server kind, is not sent.
         * @param magic Which.
         * @param body Its payload, as the server reads it.
         * @return Whether it went: connected and one of those.
         */
        bool sendHubRequest(quint32 magic, const QJsonObject& body);

        /**
         * @brief Sends one of a member's own Plexus DM frames.
         * @param magic MAGIC_PLEXUS_PEERS_FETCH, _DM_LOOKUP, _REQUESTS_SET or _PROFILES_FETCH; anything else is not sent.
         * @param body Its payload.
         * @return Whether it went: false without a signed-in connection.
         */
        bool sendPlexusDmFrame(quint32 magic, const QJsonObject& body);

        /**
         * @brief The identity key every signature and proof about a DM peer is checked under.
         * @param peerKey The peer's store key (PeerRef.h).
         * @return This server's pinned key for someone here; for someone on a linked server, the key their server
         *         was pinned by (PlexusPeersStore); empty when none is known.
         */
        QByteArray serverKeyOf(const QString& peerKey) const;

        /** @return The fingerprint (64 hex) of a remote peer's server; empty for a local peer or an unknown server. */
        QString fingerprintOfPeer(const QString& peerKey) const;

        /** @brief Withdraws an invite code nobody has used. */
        void sendInviteRevoke(const QString& code);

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
         *
         * The answer counts only for the connection that asked: the question
         * waits for a person, and by the time it is answered that connection
         * may have dropped, or another may have begun.
         *
         * @param serverId The server the question was about.
         * @param trust true to pin the key and continue, false to abort.
         * @return true if the key was pinned and the handshake goes on.
         */
        bool confirmNewServerIdentity(const QString& serverId, bool trust);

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
         * @brief Tells the server which channel this session shows, for the typing notices sent there.
         * @param channelId The channel, or 0 for none: a conversation, or nothing open.
         */
        void sendViewing(quint64 channelId);

        /**
         * @brief Asks who can see a channel, for the members list beside it.
         * @param channelId The channel, or a thread, which the server answers for by its channel.
         */
        void sendChannelViewers(quint64 channelId);

        /**
         * @brief Uploads this account's DM public key.
         * @param publicKeyHex The X25519 public key, hex encoded.
         */
        void uploadDmPublicKey(const QString& publicKeyHex);

        /**
         * @brief Uploads both halves of this account's DM identity.
         *
         * Taken only from the account's first device (no device list yet);
         * with @p reset it is Start over: the server drops the list, every
         * device's prekeys and mailboxes, ends the account's other
         * connections, and answers MAGIC_DEVICE_HELLO_RESPONSE {state: first}.
         *
         * @param dhPublicKeyHex The X25519 public key, hex encoded.
         * @param signPublicKey The Ed25519 public key.
         * @param reset Start over (protocol 54).
         */
        void uploadDmIdentityKeys(const QString& dhPublicKeyHex, const QByteArray& signPublicKey, bool reset = false);

        // --- Linked devices (protocol 54) -------------------------------------------

        /**
         * @brief Names this connection's device (MAGIC_DEVICE_HELLO); answered with its state.
         *
         * {deviceId, devicePub, signature}: the device signs the connection's
         * nonce (deviceHelloMessage()) with its own key, and the nonce is
         * spent. The login or resume answer hands out the first; every HELLO
         * answer, a refusal too, the next. One HELLO at a time: the nonce is
         * kept until the answer comes.
         *
         * @param deviceId This device's id (DeviceIdentity), the hash of @p devicePublicKey.
         * @param devicePublicKey The device's Ed25519 public key.
         * @param signature The device's signature over deviceHelloMessage() with deviceNonce().
         * @return false when nothing went: not logged in, no nonce to sign, or a HELLO still unanswered.
         */
        bool sendDeviceHello(const QString& deviceId, const QByteArray& devicePublicKey, const QByteArray& signature);

        /** @return The nonce this connection's next DEVICE_HELLO signs (32 bytes), or empty when none is held. */
        QByteArray deviceNonce() const { return deviceNonce_; }

        /** @return The account this connection logged in to, as its decimal id; empty before a login. */
        QString loggedInUserId() const { return loggedInUserId_; }

        /**
         * @brief Publishes the account's signed device list.
         * @param list {version, devices, signature}, as DeviceList::toJson() makes it.
         * @param removed The devices it drops, as the server requires them named.
         * @param admit A backup code's admit token: the list on file plus this device, from an unlinked one.
         */
        void sendDeviceListPublish(const QJsonObject& list, const QStringList& removed = {},
                                   const QByteArray& admit = {});

        /**
         * @brief Asks for a user's device list (one's own included).
         * @param userId Whose.
         * @return false when nothing went (no signed-in connection): no answer follows then.
         */
        bool requestDeviceList(const QString& userId);

        /**
         * @brief Opens a link as the device being linked: the account's one pending link.
         * @param sid The link's session id (32 lower-case hex digits).
         * @param platform This device's platform ("linux", "windows", "macos", "other").
         */
        void sendLinkWait(const QString& sid, const QString& platform);

        /** @brief Joins the account's pending link as a device already linked. */
        void sendLinkJoin();

        /**
         * @brief One payload over the paired link, an acknowledgement, or both.
         * @param payload The bytes (empty for none); at most 192 KiB.
         * @param ack How many payloads from the peer were received since the last acknowledgement (0 for none).
         */
        void sendLinkMessage(const QByteArray& payload, int ack = 0);

        /**
         * @brief Ends the link from this side.
         * @param reason A short word in capitals, or empty.
         */
        void sendLinkEnd(const QString& reason = QString());

        /**
         * @brief A sync log frame: MAGIC_SYNC_APPEND, _READ, _COMPACT_*, _SET_ENABLED, _PEER_*.
         * @param magic Which; anything outside the sync range is not sent.
         * @param obj Its payload (SyncWire builds them).
         * @return Whether it went: false without a signed-in connection.
         */
        bool sendSyncFrame(quint32 magic, const QJsonObject& obj);

        /**
         * @brief A key log frame: MAGIC_KEYLOG_HEAD or MAGIC_KEYLOG_CONSISTENCY.
         * @param magic Which; anything else is not sent.
         * @param obj Its payload: {} or {from, to}.
         * @return Whether it went: false without a signed-in connection.
         */
        bool sendKeyLogFrame(quint32 magic, const QJsonObject& obj);

        /**
         * @brief Publishes this account's prekeys.
         * @param spk The signed prekey.
         * @param opks The one-time prekeys to add to the pool.
         * @param replace They are every one this device holds: the server drops the ones it had first.
         */
        void uploadPrekeys(const PrekeyService::SignedPrekey& spk, const QVector<PrekeyService::OneTimePrekey>& opks,
                           bool replace = false);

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
         * @brief Sends one sealed direct message, or an edit, in the protocol-54 shape.
         * @param envelope As dmwire::envelope() builds it: toUserId, timestamp, body, keys,
         *        listVersion, ownListVersion, and messageId for an edit.
         * @param edit Whether it is an edit (MAGIC_DM_MESSAGE_EDIT).
         * @return false when nothing went (no connection), so no answer will come.
         */
        bool sendDmEnvelope(const QJsonObject& envelope, bool edit = false);

        /**
         * @brief Sets whether the server holds direct messages while offline.
         * @param enabled true to keep the mailbox on.
         */
        void sendDmMailboxPreference(bool enabled);

        /**
         * @brief Tells the server what this account shows of itself; see Presence.h.
         * @param fields {choice} for a presence chosen, {away} for this device being left alone or not.
         */
        void sendPresence(const QJsonObject& fields);

        /**
         * @brief Asks one device of a user to open a DM session.
         * @param toUserId The user to ask (oneself for one's own devices).
         * @param toDeviceId The device whose bundle part was used.
         * @param device true for a silent device session (an accepted conversation, or one's own
         *        devices); false for a person's request, which asks them.
         * @param ephemeralPublicKey Our X3DH ephemeral key.
         * @param spkKeyId The signed prekey of theirs we used.
         * @param hasOpk Whether a one-time prekey was used.
         * @param opkKeyId The one-time prekey used, if any.
         * @param ephemeral true if the conversation should keep no history.
         * @param first For a person's request to someone on a linked server: the first message
         *        (dmwire::firstMessage()); ignored for anyone else.
         * @return Whether it went: false without a connection, or for a linked server not known.
         * @param replaces For a device session: this device held a session with that device when
         *        it built this one (it dropped a broken one), so the other side takes it over
         *        whatever it holds, rather than keeping both as when two setups cross.
         */
        bool sendDmRequest(const QString& toUserId, const QString& toDeviceId, bool device,
                           const QByteArray& ephemeralPublicKey, qint64 spkKeyId, bool hasOpk, qint64 opkKeyId,
                           bool ephemeral, bool replaces = false, const QJsonObject& first = {});

        /**
         * @brief Accepts an incoming DM request.
         * @param toUserId The user who asked.
         * @param toDeviceId The device that asked.
         */
        void sendDmRequestAccept(const QString& toUserId, const QString& toDeviceId);

        /**
         * @brief Rejects an incoming DM request.
         * @param toUserId The user who asked.
         * @param toDeviceId The device that asked.
         * @param reason "KEYS" when it could not be answered rather than was declined; empty otherwise.
         */
        void sendDmRequestReject(const QString& toUserId, const QString& toDeviceId, const QString& reason = QString());

        /**
         * @brief Closes a DM session.
         * @param toUserId The other participant.
         */
        void sendDmSessionEnd(const QString& toUserId);

        /**
         * @brief Blocks or unblocks someone for this account.
         *
         * Answered with MAGIC_BLOCK_SET_RESPONSE; the change itself arrives as
         * MAGIC_BLOCKS_CHANGED, on this device and every other one signed in.
         * @param userId Who: a userId here, or a linked server's person's store key.
         * @param blocked Whether to block them.
         */
        void sendBlockSet(const QString& userId, bool blocked);

        /**
         * @brief Replaces the account's backup codes with a fresh set made here.
         *
         * The server is sent their verifiers, never the codes, and wants the
         * current password with them, since a backup code is one, so a
         * session alone cannot mint one. The codes are emitted through
         * backupCodesIssued() once the server has taken them.
         *
         * Since 17d-3 each code wraps the account's code key, and the keyring
         * goes with them (CodeWraps.h): the material is the one given, or
         * what setCodeMaterialSource() hands out now. Without any, the set
         * goes without wraps (an account with no device list yet).
         *
         * @param currentHash The current password's credential; see credentialFor().
         * @param material What the codes wrap; nothing for the source's.
         */
        void sendBackupCodeRegenerate(const QString& currentHash,
                                      std::optional<CodeWraps::Material> material = std::nullopt);

        /**
         * @brief Where a fresh set of codes takes the code key and keyring it wraps.
         * @param source Called on this thread when a set is made; nothing while there is none.
         */
        void setCodeMaterialSource(std::function<std::optional<CodeWraps::Material>()> source) {
            codeMaterial_ = std::move(source);
        }

        /** @return Whether the last set of codes the server took carried wraps of the code key. */
        bool lastCodesCarriedWraps() const { return lastCodesWrapped_; }

        /** @return The server's id of the last set of codes it took (CodeWraps::setIdOf()); empty before one. */
        QByteArray lastCodeSetId() const { return lastCodeSetId_; }

        /**
         * @brief Stores the wraps of a set made without them (registration, a recovery phrase's set): CODE_WRAPS_SET.
         * @param wraps kSlots of {salt, blob}.
         * @param keyring {version, blob}.
         * @param setId The set they wrap, as lastCodeSetId() named it when the set was taken.
         */
        void sendCodeWrapsSet(const QJsonArray& wraps, const QJsonObject& keyring, const QByteArray& setId);

        /**
         * @brief Spends a backup code to open its wrap of the code key: BACKUP_CODE_OPEN.
         *
         * The verifier is derived on a worker; the code is never sent. A code
         * that is not one is answered here, as the server would: INVALID_CODE.
         *
         * @param code The code as typed.
         * @return false when nothing can go (no signed-in connection): no answer follows then.
         */
        bool sendBackupCodeOpen(const QString& code);

        /**
         * @brief The password credential of this connection's sign-in, once, for the codes a recovery remakes.
         *
         * Kept from a sign-in with the password only while takeLoginCredential() may still want it:
         * forgetLoginCredential() drops it once the device is linked without a recovery.
         * @return It, or empty.
         */
        QString takeLoginCredential();

        /** @return Whether takeLoginCredential() would hand one out. */
        bool hasLoginCredential() const { return !loginCredential_.isEmpty(); }

        /** @brief Drops what takeLoginCredential() would hand out. */
        void forgetLoginCredential();

        /**
         * @brief Asks the server to delete this account.
         *
         * Taken on the current password like the other requests that cannot
         * be undone. The answer is MAGIC_ACCOUNT_DELETE_RESPONSE; after a
         * success the session is logged out.
         *
         * @param currentHash The current password's credential; see credentialFor().
         * @param removeMessages Whether the account's channel messages go too.
         * @param removeMetadata Whether nothing may be kept that names it.
         */
        void sendAccountDelete(const QString& currentHash, bool removeMessages, bool removeMetadata);

        /**
         * @brief Gives the account a new seed phrase and a fresh set of backup codes.
         *
         * Generates the phrase and a random salt here, derives the recovery
         * keypair, and sends the public half with the salt, and the verifiers
         * of a fresh set of backup codes. The server checks the password and
         * stores all of it; the phrase and the codes are then emitted through
         * recoveryProvisioned(). The owner account the server creates on its
         * first run has neither until this runs; any account can use it to
         * replace its phrase.
         *
         * @param currentHash The current password's credential; see credentialFor().
         */
        void sendRecoveryProvision(const QString& currentHash);

        /**
         * @brief The identity key of the server currently connected to.
         * @return The key, or an empty array if there is no session.
         */
        QByteArray currentServerIdentityKey() const;

        /** @return The saved-server entry of the current or last connection. */
        const QString& connectedServerId() const { return currentServerId; }

        /**
         * @brief Replaces how hosts are turned into endpoints; for tests.
         * @param resolver The resolver, taken over by this object.
         */
        void setEndpointResolver(EndpointResolver* resolver);
    signals:
        /**
         * @brief A registration completed and the account exists.
         * @param user The new account.
         * @param accountId The user-facing account id.
         * @param backupCodes The backup codes made here, shown once.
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
         * @param backupCodes The backup codes made here, shown once.
         * @param mnemonic The seed phrase, shown once.
         */
        void recoveryProvisioned(const QStringList& backupCodes, const QStringList& mnemonic);

        /**
         * @brief The server has taken a fresh set of backup codes in place of the old.
         * @param backupCodes The codes made here, shown once.
         */
        void backupCodesIssued(const QStringList& backupCodes);

        /**
         * @brief The server could not be reached, or dropped before login.
         * @param message What to show the user.
         */
        void serverUnreachable(const QString &message);

        /** @brief The connection is gone, closed by either side, whatever it was doing. */
        void connectionEnded();

        /**
         * @brief Every frame the ended connection delivered is handled, or dropped.
         *
         * After connectionEnded(): what the server answered on that connection
         * before it dropped is handled in between. Nothing more comes for what
         * was sent on it.
         */
        void connectionFramesHandled();

        /**
         * @brief A connection reached a server, before its handshake.
         *
         * Where a saved server with an automatic port was found this time.
         *
         * @param serverId The saved-server entry's identifier.
         * @param host The host connected to.
         * @param port The port connected to.
         */
        void endpointReached(const QString& serverId, const QString& host, quint16 port);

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
         * @brief The connection that raised newServerIdentityDiscovered() is gone.
         *
         * An answer to the question can no longer pin anything, so it should
         * be taken down rather than left waiting for one.
         *
         * @param serverId The server the question was about.
         */
        void serverIdentityQuestionWithdrawn(const QString& serverId);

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
         * @brief The name a server signed in a handshake, cleaned, for its saved entry.
         * @param serverId The saved-server entry's identifier.
         * @param name The name, as shown.
         */
        void serverNameUpdated(const QString& serverId, const QString& name);

        /**
         * @brief What a server said of itself in a handshake, for its saved entry.
         * @param serverId The saved-server entry's identifier.
         * @param apoptosisArmed Whether its Apoptosis Codes are armed.
         */
        void serverDetailsUpdated(const QString& serverId, bool apoptosisArmed);

        /** @brief The signed-in account's Apoptosis Code changed, or was read at login; see apoptosisState(). */
        void apoptosisStateChanged(const QJsonObject& state);

        /**
         * @brief This device is to erase what it keeps for an account, before anything of it opens.
         *
         * The login just made was with the account's Apoptosis Code, or the
         * account was erased from another device since this one last saw it.
         * Emitted while the login's answer is still being read: whoever
         * handles it erases there and then, and the login goes on as a
         * first one on a new device.
         *
         * @param accountId The account.
         * @param userId Its user id on this server.
         * @param serverTag This server, as LocalVault names it.
         * @param username The name the login was made with.
         */
        void accountErasureDue(const QString& accountId, quint64 userId, const QString& serverTag, const QString& username);

        /**
         * @brief A request about the Apoptosis Code was answered.
         * @param ok Whether it was done.
         * @param error What went wrong, translated; empty when ok.
         */
        void apoptosisAnswered(bool ok, const QString& error);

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

        /**
         * @brief The server would not take this session back. It is over, and
         *        the token it would have come back with is good for nothing.
         */
        void reconnectRefused();

    private:
        /**
         * @brief Completes the handshake once the server is known and trusted:
         *        requests may flow, and the pending action is taken.
         */
        void finishHandshake();

        /**
         * @brief Checks who the server says it is, and decides whether to go on.
         *
         * The answer to MAGIC_SERVER_INFO_REQUEST, the first frame of the
         * session. Its signature covers this connection's handshake, so it
         * also proves that the session key is shared with the holder of the
         * identity key and nobody in between. Then as before: a pinned key
         * must match, and a new one is put to the user.
         *
         * @param plain The decrypted MAGIC_SERVER_INFO.
         */
        void onServerInfo(const QByteArray& plain);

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
         * @param password The password as typed, if @p action needs one and there is no @p credential.
         * @param credential A credential derived before, for a remembered login or a retry.
         * @param inviteCode The invite code, if registration needs one.
         * @param resumeToken A resume token, which a login takes before anything else.
         */
        void beginConnection(const QString& serverId, const QString& host, quint16 port,
                             PostHandshakeAction action,
                             const QString& username, const QString& password,
                             const QString& credential, const QString& inviteCode,
                             const QString& resumeToken = {});

        /**
         * @brief Ends a retry the server answered with a refusal.
         *
         * A refusal that may pass, such as a busy server or a session the
         * server has not yet noticed is gone, is tried again later. Any other
         * ends the session.
         *
         * @param error The refusal's code.
         */
        void onReconnectLoginFailed(const QString& error);

        /**
         * @brief Derives the credential from the salt the server answered with, and logs in.
         * @param plain The decrypted MAGIC_LOGIN_SALT_RESPONSE.
         */
        void onLoginSalt(const QByteArray& plain);

        /** @brief Asks for the account's login salt, and with it whether a proof of work is wanted. */
        void askLoginSalt();

        /** @brief Overwrites and empties every pending password, credential and code. */
        void wipePendingSecrets();

        /** @brief Overwrites and empties the backup codes made for a request in flight. */
        void wipePendingBackupCodes();

        /** @brief Takes a made code set as the pending one and sends it with its verifiers, wraps and @p request's fields. */
        void sendCodeSet(quint32 magic, quint32 answer, const QStringList& codes, const QJsonArray& verifiers,
                         const CodeWraps::Made& wraps, const QString& currentHash, QString& legacy, QJsonObject request);

        /** @brief Runs @p work on a worker, then @p done here with its result, the old credential and whether the connection changed. */
        template<typename Made, typename Work, typename Done>
        void runCodeWork(const QString& currentHash, Work work, Done done);

        /** @brief Closes and forgets the socket, leaving the retry state alone. */
        void teardownSocket();

        /** @brief Connects the socket to the endpoint at endpointIndex_. */
        void connectToEndpoint();

        /**
         * @brief Moves on to the next endpoint, if there is one.
         * @return Whether one was left to try.
         */
        bool tryNextEndpoint();

        /**
         * @brief No endpoint could be reached: retries, or tells the user.
         * @param detail What went wrong, for the log and the message.
         */
        void connectionFailed(const QString& detail);

        /** @brief The server went quiet during setup: ends the attempt like an unreachable one. */
        void onSetupSilent();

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

        /** @brief The server ended the session (kicked, banned, deleted…): its closing the socket is no failure to report. */
        bool endedByServer_ = false;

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
         * reconnecting without prompting costs, on a server that hands out no
         * resume tokens. Zeroed along with the username.
         */
        QString sessionPasswordHash_;

        /** @brief The credential from before protocol 53 for the same password, while the account still needs it. */
        QString sessionLegacyCredential_;

        /** @brief Whether the account keeps a password or code from before protocol 53, as its login said. */
        bool sessionLegacy_ = false;

        /**
         * @brief The credential from before protocol 53 for each credential credentialsFor() made, while sessionLegacy_.
         *
         * Taken out, and wiped, by withLegacy() as each goes out.
         */
        mutable QHash<QString, QString> legacyFor_;

        /** @brief Adds @p field + "Legacy" to @p request, if @p credential has one in legacyFor_. */
        void withLegacy(QJsonObject& request, const QString& field, const QString& credential);

        /** @brief How many retries are made before giving up. */
        static constexpr int kMaxReconnectAttempts = 5;

        /** @brief Wait before the first retry, in milliseconds. */
        static constexpr int kBaseReconnectMs      = 1000;

        /** @brief Ceiling on the backoff, in milliseconds. */
        static constexpr int kMaxReconnectMs       = 30000;

        /**
         * @brief How long one endpoint may take to accept, when another waits behind it.
         *
         * Alone, an endpoint has the system's own time, as it always had.
         */
        static constexpr int kEndpointConnectTimeoutMs = 8000;

        /**
         * @brief How long a connected server may stay silent before the sign-in is through.
         *
         * Long enough for the server's own password hashing; counted again
         * from every read, and not while the user is asked about a new server.
         */
        static constexpr int kSetupSilenceMs = 30000;

        /** @brief Account being recovered, held until the handshake completes. */
        QString pendingBackupAccountId;

        /** @brief Backup code supplied for that recovery. */
        QString pendingBackupCode;

        /** @brief New password for that recovery, as typed, until the handshake completes. */
        QString pendingBackupNewPassword;

        /** @brief Account being recovered by seed phrase. */
        QString    pendingRecoveryAccountId;

        /** @brief New password for the seed-phrase recovery, as typed, until the challenge arrives. */
        QString    pendingRecoveryNewPassword;

        /** @brief Key derived from the seed phrase, used to sign the challenge. */
        QByteArray pendingRecoveryPrivKey;

        /** @brief The phrase to derive the recovery key from once the challenge brings its salt. */
        QStringList pendingRecoveryPhrase;

        /** @brief Seed phrase generated during registration, shown once it succeeds. */
        QStringList pendingMnemonic;

        /** @brief What to do once the handshake completes. */
        PostHandshakeAction pendingAction = PostHandshakeAction::None;

        /** @brief True once the session key is agreed, before the server has said who it is. */
        bool keyAgreed_ = false;

        /** @brief True once the server is known and trusted, and requests may flow. */
        bool handshakeCompleted = false;

        /** @brief Account name held until the handshake completes. */
        QString pendingUsername;

        /** @brief The password as typed, held until it has been turned into a credential. */
        QString pendingPassword_;

        /** @brief The credential of the login in flight, kept until it is answered. */
        QString pendingCredential_;

        /** @brief The credential from before protocol 53 that goes with it, while the account may need it; else empty. */
        QString pendingLegacyCredential_;

        /** @brief How often this login was sent back for a proof of work; it gives up after two. */
        int powRetries_ = 0;

        /** @brief The resume token the login in flight logs in with. */
        QString pendingResumeToken_;

        /** @brief The resume token the answer to the login in flight handed out. */
        QString issuedResumeToken_;

        /** @brief The nonce the next DEVICE_HELLO signs: from the login or resume answer, or the last HELLO answer. */
        QByteArray deviceNonce_;

        /** @brief A DEVICE_HELLO went and its answer has not come: no second one signs the same nonce. */
        bool helloInFlight_ = false;

        /** @brief The account the login answer named, as its decimal id. */
        QString loggedInUserId_;

        /** @brief Keeps a device nonce from a login or HELLO answer; anything not 32 bytes is no nonce. */
        void takeDeviceNonce(const QJsonObject& answer);

        /** @brief Puts a DM peer into a frame as toUserId (+ toServer for a linked server's person); false: not sent. */
        bool addressTo(QJsonObject& obj, const QString& peerKey) const;

        /** @brief Puts a DM peer into a fetch as userId (+ server and knownSize for a linked server's person). */
        bool addressFetch(QJsonObject& obj, const QString& peerKey) const;

        /** @brief Whether the login in flight was made with the password, not a token or a kept credential. */
        bool pendingByPassword_ = false;

        /** @brief The credential provisionRecoveryIfDue() sends; empty when nothing is due. */
        QString recoveryCredential_;

        /** @brief See takeLoginCredential(). */
        QString loginCredential_;

        /** @brief See setCodeMaterialSource(). */
        std::function<std::optional<CodeWraps::Material>()> codeMaterial_;

        /** @brief See lastCodesCarriedWraps(); the set in flight's, until it is answered. */
        bool lastCodesWrapped_ = false;
        bool pendingCodesWrapped_ = false;

        /** @brief See lastCodeSetId(); the set in flight's, until it is answered. */
        QByteArray lastCodeSetId_;
        QByteArray pendingSetId_;

        /**
         * @brief Checks the account a successful login names against the one known for the user.
         *
         * Remembers it when it is the same, or new and under the name the
         * user logged in with. When the server names another one, ends the
         * connection and answers the login with ACCOUNT_CHANGED instead; an
         * account it cannot compare (no decimal user id, an account id not
         * in the server's own shape) with BAD_ACCOUNT_ID.
         *
         * @param login The login's answer.
         * @return false if the login was refused.
         */
        bool acceptLoginAccount(const QJsonObject& login);

        /**
         * @brief Signs the recovery challenge with the phrase, on a worker, and sends the answer.
         *
         * The pending phrase, password and account are taken from the members
         * first; an answer for a connection that has ended is not sent.
         *
         * @param challengeObj The challenge frame's body.
         */
        void answerRecoveryChallenge(const QJsonObject& challengeObj);

        /**
         * @brief Derives the backup-code recovery request on a worker and sends it.
         *
         * Takes the pending account, code and password from the members first.
         */
        void prepareBackupCodeRecovery();

        /**
         * @brief Checks the account a successful registration names.
         *
         * Refuses (ends the connection, answers the registration with
         * ACCOUNT_CHANGED) an account id this device already keeps a vault or
         * a record for, or a name other than the one asked for; remembers it
         * otherwise. Anything but a success passes through.
         *
         * @param plain The registration's answer.
         * @return false if the registration was refused.
         */
        bool acceptRegisteredAccount(const QByteArray& plain);

        /**
         * @brief Ends the connection and answers the login with a refusal.
         * @param code The error code the login form shows.
         * @return false, for the caller to return.
         */
        bool refuseLoginAccount(const QString& code);

        /**
         * @brief Ends a connection that failed before its session began.
         *
         * While a dropped session is being retried, only this attempt: the
         * next one follows on the backoff. Otherwise, or when @p permanent,
         * the connection ends (a session being retried goes back to the
         * login) and @p why is said.
         *
         * @param why What serverUnreachable() says; empty for nothing.
         * @param permanent true for what no retry changes, such as another protocol version.
         */
        void endBeforeSession(const QString& why, bool permanent = false);

        /**
         * @brief Whether a frame is only ever an answer to a request this client made.
         * @param magic The frame's identifier.
         * @return true for registration, recovery, new codes and recovery provisioning.
         */
        static bool answersAskedOnly(quint32 magic);

        /** @brief The answers of answersAskedOnly() a request on this connection waits for. */
        QSet<quint32> awaitedAnswers_;

        /** @brief See lastLoginRefusalPasses(). */
        bool lastLoginRefusalPasses_ = false;

        /** @return Whether @p error is a refusal that passes; see lastLoginRefusalPasses(). */
        static bool refusalPasses(const QString& error);

        /**
         * @brief The resume token a retry logs back in with.
         *
         * Single-use, and worth nothing once its chain is ended. Held instead
         * of the credential when the server hands them out. Zeroed the moment
         * retrying is disarmed.
         */
        QString sessionResumeToken_;

        /** @brief The login salt of the login in flight. */
        QString pendingLoginSalt_;

        /** @brief The account's login salt, from its login, for credentialFor(). */
        QString sessionLoginSalt_;

        /** @brief A new credential sent with a password change, kept until it is accepted. */
        QString pendingNewCredential_;

        /** @brief The backup codes made for a registration, regeneration or provisioning in flight. */
        QStringList pendingBackupCodes_;

        /** @brief Invite code held until the handshake completes. */
        QString pendingInviteCode;

        /** @brief Host of the current or most recent connection. */
        QString currentHost;

        /** @brief Port of the current or most recent connection. */
        quint16 currentPort = 0;

        /** @brief Works out the endpoints of currentHost and currentPort. */
        EndpointResolver* resolver_ = nullptr;

        /** @brief Where this connection may be had, in the order they are tried. */
        QList<Endpoint> endpoints_;

        /** @brief The endpoint being tried. */
        int endpointIndex_ = 0;

        /** @brief This connection reached a server; from then on no other endpoint is tried. */
        bool reachedServer_ = false;

        /** @brief Gives up on an endpoint that does not answer, when another waits. */
        QTimer* endpointTimer_ = nullptr;

        /** @brief Gives up on a connected server that stops answering before the sign-in is through. */
        QTimer* setupTimer_ = nullptr;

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
            quint32    magic;      ///< The frame's protocol identifier.
            QByteArray body;       ///< Its decrypted body.
            quint64    generation; ///< The connection it came on; see connectionGeneration_.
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

        /** @brief Bytes held in pendingFrames_, against kMaxPendingBytes. */
        qint64 pendingFrameBytes_ = 0;

        /**
         * @brief Counts connections; a new one, or the end of one, moves it on.
         *
         * A handler can wait in a nested event loop for the user, and the
         * connection it came on can end meanwhile. Frames left over from it are
         * dropped instead of being handed on as if the next connection sent them.
         */
        quint64 connectionGeneration_ = 0;

        /** @brief A seed-phrase recovery request went out on this connection and its challenge is awaited. */
        bool awaitingRecoveryChallenge_ = false;

        /** @brief A drain is already posted; do not post a second. */
        bool drainScheduled_ = false;

        /** @brief A drain is running; see drainPendingFrames(). */
        bool draining_ = false;

        /** @brief The connection ended while a drain waited on the user, or frames were held: connectionFramesHandled() comes after them. */
        bool endedWhileDraining_ = false;

        /** @brief Frames wait in the queue, undrained; see holdFrames(). */
        bool framesHeld_ = false;

        /** @brief Which mailbox table a frame's row was in. */
        enum class MailboxTable { Messages = 0, Controls = 1 };

        /** @brief The mailbox row a frame came from; id 0 for a frame that came from none. */
        struct MailboxMark {
            MailboxTable table = MailboxTable::Messages;
            quint64 id = 0;
        };

        /** @brief What of one mailbox table is handled and acknowledged on this connection. */
        struct MailboxAck {
            quint64 handled = 0;      ///< The highest id handled.
            quint64 acked = 0;        ///< The highest id the server was told of.
            QSet<quint64> held;       ///< Ids not yet handled for good; see holdMailboxFrame().
            std::set<quint64> seen;   ///< Ids handled on this connection, the newest kMailboxSeenIds.
        };

        /** @return The row a frame came from, read from its body; id 0 if it came from none or says so wrongly. */
        static MailboxMark mailboxMarkOf(quint32 magic, const QByteArray& body);

        /** @brief The frame being handled has been; it counts towards the next acknowledgement. */
        void noteMailboxHandled(const MailboxMark& mark);

        /** @return The highest id of a table that may be acknowledged: handled, and below every one held. */
        quint64 mailboxLevel(MailboxTable table) const;

        /** @brief Acknowledges what is handled, now or at most every kMailboxAckMs. */
        void kickMailboxAck();

        /** @brief Waits until what the handled frames changed is on disk, then tells the server. */
        void sendMailboxAck();

        /** @brief Forgets what was handled on the connection that ended. */
        void resetMailboxAck();

        MailboxAck mailboxAck_[2];

        /** @brief The DM identity is installed on this connection; see setDmIdentityOpen(). */
        bool dmIdentityOpen_ = false;

        /** @brief A mailbox frame came with no identity: nothing more is acknowledged on this connection. */
        bool mailboxAckBlocked_ = false;
        MailboxMark currentMailbox_;

        /** @brief holdMailboxFrame() was called during replayMailboxFrame(). */
        bool replayHeld_ = false;
        bool mailboxAckInFlight_ = false;
        QElapsedTimer mailboxAckSince_;
        QTimer* mailboxAckTimer_ = nullptr;

        /**
         * @brief Queues a decoded frame and schedules a drain if needed.
         * @param magic The frame's protocol identifier.
         * @param body Its decrypted body.
         * @return false if the queue is full, and the connection has to end.
         */
        bool queueFrame(quint32 magic, const QByteArray& body);

        /**
         * @brief Forgets a trust question still waiting for its answer.
         *
         * Called whenever the connection that asked it ends, so a late "trust"
         * cannot pin a key on a connection that is no longer there.
         */
        void abandonIdentityQuestion();

        /** @brief Hands queued frames to MessageController, in order. */
        void drainPendingFrames();

        /** @brief Pinned identity keys of every saved server. */
        ServerTrustStore trustStore;

        /** @brief Identifier of the server being connected to. */
        QString currentServerId;

        /** @brief Our handshake nonce, checked against the server's reply. */
        QByteArray clientNonce;

        /** @brief The server's ephemeral key, for the transcript its signature covers. */
        QByteArray pendingServerEphemeralPub;

        /** @brief The server's identity key, held while the user confirms it. */
        QByteArray pendingServerIdentityKey;

        /** @brief The name the server announced during the handshake. */
        QString pendingServerName;

        /** @brief The name the server signed in this handshake, cleaned; told once the handshake is done. */
        QString announcedName_;

        /** @brief The icon the server announced during the handshake. */
        QByteArray pendingIconBytes;

        /** @brief Whether the server said its Apoptosis Codes are armed, in this connection's handshake. */
        bool apoptosisArmed_ = false;

        /** @brief See apoptosisState(). */
        QJsonObject apoptosisState_;

        /** @brief See holdsApoptosisCredential(). */
        QString apoptosisCredential_;

        /** @brief See accountErased(). */
        bool accountErased_ = false;

        /** @brief The salt and name of the account just registered, for holdFirstLoginCode(). */
        QString registeredSalt_;
        QString registeredUsername_;
        QString pendingRegisterSalt_;

        /** @brief A new account's first code, for its first login by password; see holdFirstLoginCode(). */
        struct FirstLoginCode {
            QByteArray server;   ///< The server's identity key.
            QString username;    ///< Case-folded.
            QString credential;  ///< The code's login credential.
            bool own = false;
        } firstLoginCode_;

        /**
         * @brief Reads the code's state, and whether to erase this device's copy, from a login's answer.
         * @param login The answer, already known to be a success for the expected account.
         */
        void onLoginApoptosis(const QJsonObject& login);

        /** @brief The connection is a Probe: a server that cannot be reached is not worth a warning. */
        bool quietProbe_ = false;

        /** @brief The socket itself, null when disconnected. */
        QTcpSocket* socket;

        /** @brief Where decrypted frames are delivered. */
        MessageController* messageController;
    };
}
