/**
 * @file DmIdentityController.h
 * @brief Owns DM identity/prekey provisioning: extracted from AppController.
 * @author SashexSRB
 *
 * Implements IDmKeyStore so DmSessionController can reach the prekey private
 * keys without holding a concrete DmIdentityController*.
 *
 * Responsibility: after a successful login/register, generate or load this
 * account's long-lived DM identity keypair and prekey bundle, upload the
 * public halves to the server, and keep the one-time-prekey supply topped up
 * as the server reports it running low. Nothing here knows about handshakes,
 * conversations, or message content — see DmSessionController /
 * DmMessageController for those.
 */

#pragma once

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
    explicit DmIdentityController(
        session::ClientSession* session,
        MessageController*      messageController,
        network::SocketManager* socketManager,
        QObject*                parent = nullptr
    );

    /** @brief Connects to MessageController's DM-identity-relevant signals. Call once. */
    void connectSignals();

public slots:
    /**
     * @brief Generates or loads this account's DM identity and provisions prekeys.
     *
     * @param accountId     Store key for this account's local identity/prekey files.
     * @param storageSecret The account's storage secret, which AuthController
     *                      derives for every entry path - login, registration
     *                      and auto-login alike. The caller is responsible for
     *                      scrubbing its own copy after this call returns; this
     *                      method takes a copy and scrubs that copy before
     *                      returning.
     *
     * This no longer takes an isNewAccount flag. It used to, because
     * registration and login disagreed about whether the secret was the
     * password or its hash, and this method reconciled them - which left
     * auto-login, a third path, passing nothing at all and silently getting no
     * DM identity. The secret is now derived in one place and passed through.
     */
    void ensureDmIdentity(const QString& accountId, QString storageSecret);

    /**
     * @brief Private key for the signed prekey matching @p spkKeyId.
     *
     * Checks both the current and the previous (mid-rotation) signed prekey,
     * since a peer may have fetched a bundle just before rotation.
     *
     * @return The private key, or an empty QByteArray if @p spkKeyId matches
     *         neither — meaning the request is stale or forged.
     */
    QByteArray signedPrekeyPrivateKey(qint64 spkKeyId) const override;

    /**
     * @brief Private key for the one-time prekey @p opkKeyId, without consuming it.
     * @return The private key, or an empty QByteArray if not found (already
     *         consumed by a concurrent request, or unknown).
     */
    QByteArray oneTimePrekeyPrivateKey(qint64 opkKeyId) const override;

    /**
     * @brief Removes the one-time prekey @p opkKeyId from the bundle and persists
     *        the change to disk so it cannot be reused by a second handshake.
     *
     * Call only after a handshake using this OPK has actually succeeded.
     */
    void consumeOneTimePrekey(qint64 opkKeyId) override;

    /**
     * @brief Scrubs and drops the in-memory prekey bundle. Call on logout/disconnect.
     *
     * Does not touch the on-disk store — the bundle is reloaded from there on
     * the next @ref ensureDmIdentity for this account.
     */
    void clearLocalPrekeys();

    /**
     * @brief Remembers a submitted password change until the server rules on it.
     *
     * The vault is only re-wrapped once MessageController reports the update
     * succeeded. Re-wrapping on submit would lock the user out of their own DM
     * material every time the server rejected the change - a wrong current
     * password being the obvious case.
     */
    void onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

    /**
     * @brief Supplies this account's plaintext backup codes so a wrap can be
     *        written for each.
     *
     * Called at registration, and again whenever codes are regenerated - the
     * only moments the client holds them. The wraps can only be written once
     * the vault is open, and registration and DM provisioning complete in no
     * guaranteed order, so the codes are held until both are ready and applied
     * by whichever arrives second.
     */
    void onBackupCodesAvailable(const QString& accountId, const QStringList& codes);

    /**
     * @brief Remembers a submitted backup-code recovery until the server rules
     *        on it.
     *
     * On success the master key is reopened through that code's wrap and
     * re-wrapped under the new password, so the account keeps its DM history.
     */
    void onBackupCodeRecoverySubmitted(const QString& accountId,
                                       const QString& code,
                                       const QString& newSecret);

    /**
     * @brief Remembers a submitted seed-phrase recovery until the server rules
     *        on it.
     *
     * On success the account's local DM material is purged. This is the nuclear
     * option working as designed, not a failure - the seed phrase restores
     * access to the account and costs you the history. Backup codes are the
     * path that keeps it.
     */
    void onSeedPhraseRecoverySubmitted(const QString& accountId);

signals:
    /** @brief Emitted once identity + prekeys are provisioned and uploaded. */
    void identityReady();

    /** @brief Emitted if identity/prekey setup throws. The session is left without DM identity. */
    void identityFailed(const QString& error);

private:
    session::ClientSession* session_;
    MessageController*      messageController_;
    network::SocketManager* socketManager_;

    network::PrekeyService::PrekeyBundle prekeyBundle_;

    void ensurePrekeys(const QString& accountId, const QByteArray& masterKey, bool isFirstTimeIdentity);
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
     * Takes the account from the session rather than the wire: regeneration is
     * only possible while logged in, so the account is never in question.
     */
    void onBackupCodesRegenerated(const QStringList& codes);


    /** @brief Writes the backup-code wraps if both codes and an open vault exist. */
    void applyPendingBackupCodeWraps();

    /** @brief Acts on whichever recovery was in flight. */
    void onRecoverySucceeded();

    /** @brief Drops a pending recovery; the server did not accept it. */
    void onRecoveryFailed();

    /** @brief Clears everything held for a pending recovery. */
    void forgetPendingRecovery();

    // Set between submitting a password change and the server's answer. Both
    // are storage secrets (SHA-256 of the password), never the password itself.
    QString pendingOldSecret_;
    QString pendingNewSecret_;

    // Plaintext backup codes, held only as long as it takes to write their
    // wraps. Never persisted in any form other than the wraps themselves.
    QString     pendingCodesAccountId_;
    QStringList pendingBackupCodes_;

    /**
     * @brief Which recovery is waiting on the server, if any.
     *
     * Both recovery flows end in the same recoverySuccessful signal, so this is
     * what tells them apart - and they do opposite things, so getting it wrong
     * would either destroy data that should have survived or keep data the user
     * asked to have destroyed.
     */
    enum class PendingRecovery { None, BackupCode, SeedPhrase };
    PendingRecovery pendingRecovery_ = PendingRecovery::None;

    QString pendingRecoveryAccountId_;
    QString pendingRecoveryCode_;
    QString pendingRecoveryNewSecret_;
};

} // namespace synapsys::controller