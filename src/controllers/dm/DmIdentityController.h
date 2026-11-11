/**
 * @file DmIdentityController.h
 * @brief Owns DM identity and prekey provisioning.
 * @author SashexSRB
 *
 * After a login or registration, generates or loads this account's long-lived
 * DM identity and prekey bundle, uploads the public halves, and keeps the
 * one-time-prekey supply topped up as the server reports it running low.
 *
 * Implements IDmKeyStore so DmSessionController can reach the prekey private
 * keys without holding a concrete pointer to this class.
 */

#pragma once

#include <QElapsedTimer>
#include <QFuture>
#include <QObject>
#include <QStringList>
#include <QString>

#include "src/network/PrekeyService.h"
#include "src/network/DmIdentityService.h"
#include "src/controllers/dm/IDmKeyStore.h"

namespace synapsys::session { class ClientSession; }

namespace synapsys::network {
    class SocketManager;
}

namespace synapsys::controller {

class MessageController;

/**
 * @class DmIdentityController
 * @brief Generates/loads DM identity + prekeys and keeps the prekey supply healthy.
 */
class DmIdentityController : public QObject, public IDmKeyStore {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller.
     * @param session The per-login session state.
     * @param messageController Parses server frames and emits application events.
     * @param socketManager The connection to the server.
     * @param parent Qt parent object.
     */
    explicit DmIdentityController(
        session::ClientSession* session,
        MessageController*      messageController,
        network::SocketManager* socketManager,
        QObject*                parent = nullptr
    );

    /** @brief Connects MessageController's DM identity signals. Call once. */
    void connectSignals();

    /**
     * @brief Drops whatever waits on the session that is ending.
     *
     * A vault still being opened is not installed when it is, and a pending
     * password change or recovery is forgotten. Call on logout.
     */
    void resetPending();

public slots:
    /**
     * @brief Generates or loads this account's DM identity and provisions prekeys.
     *
     * Opens the vault with the password's storage secret, adding a device
     * wrap when @p deviceKey comes with it; or, for a remembered login, with
     * @p deviceKey alone, which never sets anything aside. Scrubs its own
     * copies of both before returning; the caller scrubs theirs.
     *
     * The vault is opened on a worker thread (Argon2id); the socket's frames
     * are held meanwhile, and identityReady() or identityFailed() follows.
     *
     * @param accountId Store key for this account's local identity and prekey files.
     * @param storageSecret The account's storage secret, derived identically by
     *        login and registration; empty for a remembered login.
     * @param deviceKey The remembered login's device key, or empty.
     */
    void ensureDmIdentity(const QString& accountId, QString storageSecret, QByteArray deviceKey);

    /**
     * @brief The private half of one signed prekey.
     *
     * Checks the previous signed prekey as well as the current one, since a
     * peer may have fetched their bundle just before a rotation.
     *
     * @param spkKeyId Which signed prekey is wanted.
     * @return The key, or empty if neither matches, meaning the request is
     *         stale or forged.
     */
    QByteArray signedPrekeyPrivateKey(qint64 spkKeyId) const override;

    /** @copydoc IDmKeyStore::claimHandshake */
    bool claimHandshake(qint64 spkKeyId, const QByteArray& ephemeralPublicKey) override;

    /** @copydoc IDmKeyStore::republishPrekeys */
    void republishPrekeys() override;

    /**
     * @brief The private half of one one-time prekey, without consuming it.
     * @param opkKeyId Which one-time prekey is wanted.
     * @return The key, or empty if it is unknown or already consumed.
     */
    QByteArray oneTimePrekeyPrivateKey(qint64 opkKeyId) const override;

    /**
     * @brief Removes a one-time prekey and persists the change.
     *
     * Call only after a handshake using it has actually succeeded, so it cannot
     * be reused by a second one.
     *
     * @param opkKeyId The prekey that was used.
     */
    void consumeOneTimePrekey(qint64 opkKeyId) override;

    /**
     * @brief Scrubs and drops the in-memory prekey bundle. Call on logout.
     *
     * Leaves the on-disk store alone; the bundle is reloaded from it on the
     * next @ref ensureDmIdentity for this account.
     */
    void clearLocalPrekeys();

    /**
     * @brief Makes a new master key, wrapped under the new password, next to the old one.
     *
     * On a worker (LocalVault::beginRotation, pending). The server's answer
     * then keeps one of the two: the new key if it took the change, and every
     * file is sealed again under it; the old one if it refused. An answer
     * that never comes (the connection ended) leaves both, and the next login
     * with a password keeps the one that password opens.
     *
     * Until linked devices (17d) the backup codes wrap the master key, so a
     * new key needs new codes: once the change is taken, they are asked for
     * with @p newCredential, and shown.
     *
     * @param oldSecret The storage secret currently on the vault (unused: the
     *        session holds the master key).
     * @param newSecret The new password's storage secret.
     * @param newCredential The new password's credential, for the new codes; empty for none.
     */
    void onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret,
                                   const QString& newCredential = QString());

    /**
     * @brief Replaces this device's master key, with the password unchanged.
     *
     * Settings -> Security, "Replace local keys". Checks that @p storageSecret
     * opens the vault, makes a new key under it, seals every file again in
     * the background, and asks for new backup codes with @p credential.
     * localKeysReplaced() says how it went.
     *
     * @param storageSecret The current password's storage secret.
     * @param credential The current password's credential, for the new codes.
     */
    void replaceLocalKeys(const QString& storageSecret, const QString& credential);

    /**
     * @brief Supplies this account's plaintext backup codes so wraps can be written.
     *
     * The wraps need an open vault, and provisioning and registration complete
     * in no guaranteed order, so the codes are held until both are ready.
     *
     * @param accountId The account they belong to.
     * @param codes The plaintext codes, held only until their wraps are written.
     */
    void onBackupCodesAvailable(const QString& accountId, const QStringList& codes);

    /**
     * @brief Remembers a submitted backup-code recovery until the server rules on it.
     *
     * On success the master key is reopened through that code's wrap, so the
     * account keeps its DM history, and replaced by a new one under the new
     * password (LocalVault::recoverWithBackupCode).
     *
     * @param accountId The account being recovered.
     * @param code The backup code supplied.
     * @param newSecret The storage secret the new key is wrapped under.
     */
    void onBackupCodeRecoverySubmitted(const QString& accountId,
                                       const QString& code,
                                       const QString& newSecret);

    /**
     * @brief Remembers a submitted seed-phrase recovery until the server rules on it.
     *
     * On success the account's local DM material is purged. That is the design,
     * not a failure: backup codes are the path that keeps the history.
     *
     * @param accountId The account being recovered.
     */
    void onSeedPhraseRecoverySubmitted(const QString& accountId);

signals:
    /** @brief Identity and prekeys are provisioned and uploaded. */
    void identityReady();

    /**
     * @brief Setup failed; the session is left without DM identity.
     * @param error What went wrong.
     */
    void identityFailed(const QString& error);

    /**
     * @brief What this device had for the account would not open and was set
     *        aside, and a new DM identity was made in its place.
     *
     * Emitted after identityReady(). The local DM history and verified
     * contacts are gone from view, and peers will see a new safety number.
     *
     * @param discarded How many store files were set aside.
     */
    void identityReplaced(int discarded);

    /**
     * @brief The session's master key was replaced; the remembered login's wrap follows it.
     * @param accountId The account.
     */
    void masterKeyReplaced(const QString& accountId);

    /**
     * @brief How replaceLocalKeys() went.
     * @param ok true once the new key is in place.
     * @param error Why not: WRONG_PASSWORD, BUSY, PENDING or a description.
     */
    void localKeysReplaced(bool ok, const QString& error);

    /** @brief The backup codes no longer keep this device's history: new ones should be made. */
    void backupCodesStale();

private:
    /** @brief The per-login session state. */
    session::ClientSession* session_;

    /** @brief Parses server frames and emits application events. */
    MessageController*      messageController_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief This account's prekeys, held unsealed for the session. */
    network::PrekeyService::PrekeyBundle prekeyBundle_;

    /**
     * @brief Most one-time prekeys kept on this machine.
     *
     * Two batches: what the server holds, and as many again taken by peers
     * whose first message has not come yet. Beyond that the oldest go.
     */
    static constexpr int kMaxLocalOneTimePrekeys = 200;

    /** @brief How long after a replenish another low count is taken as the same one. */
    static constexpr qint64 kReplenishQuietMs = 60 * 1000;

    /** @brief Since the last replenish; invalid before the first. */
    QElapsedTimer lastReplenish_;

    /**
     * @brief Loads or generates the prekey bundle and uploads it.
     * @param accountId The account to provision.
     * @param masterKey The account's master key.
     * @param isFirstTimeIdentity Whether the identity was just generated.
     */
    void ensurePrekeys(const QString& accountId, const QByteArray& masterKey, bool isFirstTimeIdentity);

    /**
     * @brief Replenishes one-time prekeys when the server reports them low.
     *
     * Once per kReplenishQuietMs: a count sent again, or one from before the
     * last upload arrived, asks for nothing more. The local store stays
     * within kMaxLocalOneTimePrekeys, the oldest keys dropped first.
     *
     * @param count How many the server says are left.
     */
    void onPrekeyCountReceived(int count);

    /** @brief The pending password change was taken: the new wrap stays. */
    void onProfileUpdateSucceeded();

    /** @brief The pending password change was refused: the new wrap goes. */
    void onProfileUpdateFailed();

    /** @brief Keeps or drops the new password wrap, as passwordAnswer_ says. */
    void settlePasswordChange(const QString& accountId);

    /** @brief Forgets a pending password change; what is on disk stays. */
    void forgetPendingPasswordChange();

    /**
     * @brief Puts a new master key in place of the session's.
     *
     * The keys it replaced are held, so what is not sealed again yet still
     * opens; the open stores seal under the new key from now on; and the
     * files are sealed again in the background (VaultRotation).
     *
     * @param accountId The account.
     * @param newKey The vault's new current key.
     */
    void switchToKey(const QString& accountId, const QByteArray& newKey);

    /**
     * @brief Puts an opened vault's identity in the session and provisions prekeys.
     * @param accountId The account.
     * @param masterKey Its master key.
     * @param identity Its identity keys.
     * @param isFirstTimeIdentity Whether the identity was just made.
     * @param reset Whether the vault was set aside and started afresh.
     * @param discarded How many store files were set aside.
     * @param quiet Nothing is said of a reset.
     * @param oldKeys The keys a rotation in progress replaced; its sealing goes on.
     */
    void installIdentity(const QString& accountId, const QByteArray& masterKey,
                         const network::DmIdentityService::Identity& identity, bool isFirstTimeIdentity,
                         bool reset, int discarded, bool quiet = false,
                         const QList<QByteArray>& oldKeys = {});

    /**
     * @brief A fresh set of codes arrived; rewrite the wraps for this account.
     *
     * Takes the account from the session rather than the wire, since
     * regeneration is only possible while logged in.
     *
     * @param codes The plaintext codes just issued.
     */
    void onBackupCodesRegenerated(const QStringList& codes);

    /**
     * @brief Uploads the identity and prekeys held back while the password had to change.
     *
     * The server refuses both until then; the vault was opened at login all
     * the same, since the password change re-wraps it.
     */
    void onPasswordChangeCompleted();

    /** @brief Writes the backup-code wraps if both codes and an open vault exist. */
    void applyPendingBackupCodeWraps();

    /** @brief Acts on whichever recovery was in flight. */
    void onRecoverySucceeded();

    /** @brief Drops a pending recovery; the server did not accept it. */
    void onRecoveryFailed();

    /** @brief Clears everything held for a pending recovery. */
    void forgetPendingRecovery();

    /** @brief Moves on with every ensureDmIdentity() and logout; an older opening is dropped. */
    quint64 openRequest_ = 0;

    /** @brief The opening still running, 0 for none; see kMaxOpenMs. */
    quint64 openPending_ = 0;

    /** @brief Longest the vault may take to open while the socket's frames are held. */
    static constexpr int kMaxOpenMs = 60 * 1000;

    /** @brief Moves on whenever a pending password change is given up. */
    quint64 passwordRequest_ = 0;

    /** @brief A password change was sent and its answer is awaited. */
    bool passwordChangePending_ = false;

    /** @brief The new password's wrap, once the worker has added it. */
    QString pendingWrapId_;

    /** @brief The new master key the pending password change made; wiped when it settles. */
    QByteArray pendingNewKey_;

    /** @brief The new password's credential, for the new backup codes once the change is taken. */
    QString pendingCredential_;

    /** @brief A replaceLocalKeys() is running. */
    bool replacing_ = false;

    /** @brief Moves on with every replaceLocalKeys() and logout; an older one's result is dropped. */
    quint64 replaceRequest_ = 0;

    /** @brief The last replaceLocalKeys() worker, which a password change waits for. */
    QFuture<void> replaceWork_;

    /** @brief What the server said to the pending password change. */
    enum class PasswordAnswer { None, Accepted, Refused };

    /** @brief See PasswordAnswer. */
    PasswordAnswer passwordAnswer_ = PasswordAnswer::None;

    /** @brief The last fire-and-forget vault write on a worker (backup-code wraps, recovery). */
    QFuture<void> vaultWork_;

    /** @brief Account the pending backup codes belong to. */
    QString     pendingCodesAccountId_;

    /**
     * @brief Plaintext backup codes, held only until their wraps are written.
     *
     * Never persisted in any form other than the wraps themselves.
     */
    QStringList pendingBackupCodes_;

    /**
     * @brief Which recovery is waiting on the server, if any.
     *
     * Both flows end in the same recoverySuccessful signal and then do opposite
     * things, so this is what tells them apart.
     */
    enum class PendingRecovery {
        None,       ///< Nothing is in flight.
        BackupCode, ///< A backup-code recovery, which keeps the DM history.
        SeedPhrase  ///< A seed-phrase recovery, which purges it.
    };

    /** @brief Which recovery is waiting on the server. */
    PendingRecovery pendingRecovery_ = PendingRecovery::None;

    /** @brief Account the pending recovery is for. */
    QString pendingRecoveryAccountId_;

    /** @brief Backup code supplied for the pending recovery. */
    QString pendingRecoveryCode_;

    /** @brief Storage secret to wrap the new key under if the recovery is accepted. */
    QString pendingRecoveryNewSecret_;
};

} // namespace synapsys::controller