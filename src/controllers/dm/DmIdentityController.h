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
#include <QObject>
#include <QStringList>
#include <QString>

#include "src/network/PrekeyService.h"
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

public slots:
    /**
     * @brief Generates or loads this account's DM identity and provisions prekeys.
     *
     * Opens the vault with the password's storage secret, adding a device
     * wrap when @p deviceKey comes with it; or, for a remembered login, with
     * @p deviceKey alone, which never sets anything aside. Scrubs its own
     * copies of both before returning; the caller scrubs theirs.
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
     * @brief Remembers a submitted password change until the server rules on it.
     *
     * Re-wrapping on submit would lock the user out of their own DM material
     * every time the server refused the change.
     *
     * @param oldSecret The storage secret currently on the vault.
     * @param newSecret The storage secret to wrap under if it is accepted.
     */
    void onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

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
     * account keeps its DM history.
     *
     * @param accountId The account being recovered.
     * @param code The backup code supplied.
     * @param newSecret The storage secret to re-wrap under.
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

    /** @brief Re-wraps the vault if a password change is pending. */
    void onProfileUpdateSucceeded();

    /** @brief Drops a pending password change; the server did not accept it. */
    void onProfileUpdateFailed();

    /** @brief Clears both pending secrets. */
    void forgetPendingPasswordChange();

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

    /** @brief Storage secret on the vault while a password change is pending. */
    QString pendingOldSecret_;

    /** @brief Storage secret to wrap under if that change is accepted. */
    QString pendingNewSecret_;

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

    /** @brief Storage secret to re-wrap under if the recovery is accepted. */
    QString pendingRecoveryNewSecret_;
};

} // namespace synapsys::controller