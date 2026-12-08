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
 *
 * Since protocol 54 (linked devices) the vault opening is followed by the
 * device's own file (DeviceIdentity) and a DEVICE_HELLO naming it. What the
 * server answers decides the rest: the account's first device uploads its
 * identity keys and prekeys and publishes its device list (version 1, itself);
 * a linked device verifies and keeps its own list and uploads its prekeys; an
 * unlinked one waits to be linked (LinkController), or, if it held the
 * account and was on its own list before, was removed: what it held is
 * erased when a newer list signed by the account's key leaves it out, and
 * moved aside into quarantine when nothing confirms it (DeviceRemoval.h).
 * identityReady() is said once the device is linked, not before.
 *
 * DEVICE_HELLO is signed with the device's own key (DeviceIdentity) over the
 * nonce the server handed this connection, so the id alone proves nothing.
 */

#pragma once

#include <QElapsedTimer>
#include <QFuture>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QString>

#include <functional>
#include <optional>

#include "src/vault/AccountKeys.h"
#include "src/vault/CodeWraps.h"
#include "src/crypto/DeviceList.h"
#include "src/crypto/PrekeyService.h"
#include "src/crypto/DmIdentityService.h"
#include "src/controllers/dm/IDmKeyStore.h"
#include "src/controllers/dm/DmMessageHooks.h"

enum class Magic : quint32;

namespace synapsys::session { class ClientSession; }

namespace synapsys::network {
    class SocketManager;
}

namespace synapsys::controller {

class MessageController;

/** @brief Generates/loads DM identity + prekeys and keeps the prekey supply healthy. */
class DmIdentityController : public QObject, public IDmKeyStore, public DmDeviceLink {
    Q_OBJECT
public:
    /** @brief Where this device stands with the server, as the last DEVICE_HELLO answer said. */
    enum class DeviceState {
        Unknown,   ///< No answer yet on this connection.
        First,     ///< The account has no device list: this device is publishing the first.
        Linked,    ///< On the account's list: DM works.
        Unlinked   ///< Not on the list: to be linked (LinkController), or Start over.
    };
    Q_ENUM(DeviceState)

    /**
     * @brief Builds the controller.
     * @param session The per-login session state.
     * @param messageController Parses server frames and emits application events.
     * @param socketManager The connection to the server.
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
     *
     * @param keepCodes Keeps a registration's codes waiting for their wraps (the reset a sign-in
     *        starts with); a logout passes false, and they are wiped.
     */
    void resetPending(bool keepCodes = false);

    /** @return Where this device stands; see DeviceState. */
    DeviceState deviceState() const { return deviceState_; }
    bool deviceLinked() const override { return deviceState_ == DeviceState::Linked; }

    /** @return The most devices the server allows an account (from DEVICE_HELLO), 5 until it said. */
    int maxDevices() const { return maxDevices_; }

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
     * The backup codes stay: they wrap the account's code key,
     * not this key.
     *
     * @param oldSecret The storage secret currently on the vault (unused: the
     *        session holds the master key).
     * @param newSecret The new password's storage secret.
     */
    void onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret);

    /**
     * @brief Replaces this device's master key, with the password unchanged.
     *
     * Settings -> Security, "Replace local keys". Checks that @p storageSecret
     * opens the vault, makes a new key under it and seals every file again in
     * the background. The backup codes stay: they wrap the account's code
     * key, not this key. localKeysReplaced() says how it went.
     *
     * @param storageSecret The current password's storage secret.
     */
    void replaceLocalKeys(const QString& storageSecret);

    /**
     * @brief Supplies a fresh set of backup codes whose wraps of the code key did not go with them.
     *
     * Registration and a recovery phrase's new set: the codes are held
     * until this device is linked and holds the code key (the first device
     * makes it once the server answers first), then their wraps go up with
     * CODE_WRAPS_SET, and the codes are wiped.
     *
     * @param accountId The account they belong to.
     * @param codes The plaintext codes, held only until their wraps are made.
     */
    void onBackupCodesAvailable(const QString& accountId, const QStringList& codes);
    /**
     * @brief Notes a submitted backup-code recovery until the server rules on it.
     *
     * Nothing is done to this device's vault: the new password will not open
     * it, the next sign-in starts a new one, and the code's wrap of the code
     * key brings the account back (CodeRecoveryController).
     *
     * @param accountId The account being recovered.
     */
    void onBackupCodeRecoverySubmitted(const QString& accountId);
    /**
     * @brief What a set of codes wraps on the server: the code key and the keyring with the identity.
     * @param keys The pair to wrap; nullptr for the one held (a removal passes the pair it is about to install).
     * @return It (wipe it), or nothing while there is no account, identity or key pair.
     */
    std::optional<network::CodeWraps::Material> codeMaterial(const network::AccountKeys::Keys* keys = nullptr) const;

    /** @brief Where the keyring wrap takes who wrote to the sync log (SyncLogController::gateSeed()). */
    void setGateSource(std::function<QJsonObject()> source) { gateSource_ = std::move(source); }
    /**
     * @brief Takes up an identity a backup code's keyring brought (written to disk by the caller).
     *
     * For CodeRecoveryController before this device adds itself to the list:
     * the session holds it from now on and prekeys made under the old one go.
     *
     * @return Whether the identity changed; false while linked.
     */
    bool adoptRecoveredIdentity();
    /**
     * @brief Remembers a submitted seed-phrase recovery until the server rules on it.
     *
     * On success the account's local DM material is purged. That is the design,
     * not a failure: backup codes are the path that keeps the history.
     *
     * @param accountId The account being recovered.
     */
    void onSeedPhraseRecoverySubmitted(const QString& accountId);

    /**
     * @brief Start over, from an unlinked device (or a first one held back, see deviceListLost()):
     *        a new identity, and this device the account's only one.
     *
     * Erases the account's material here first (keeping the vault and this
     * device's id), makes new identity keys and account keys, and uploads the
     * keys with reset: the server drops the old list and every other
     * device's prekeys and mailboxes and ends their connections. Its answer
     * (state first) then publishes the new list. The caller asks twice.
     *
     * @return false when this device is neither unlinked nor held back, or the vault is not open.
     */
    bool startOver();

    /**
     * @brief Reads the identity a link transfer just wrote, and names this device to the server again.
     *
     * For LinkController once the transfer is in and the old device has
     * published the list with this one on it: DEVICE_HELLO again, which now
     * answers linked.
     *
     * @return false when the written identity does not open, or did not sign
     *         the account's device list that came with it.
     */
    bool reloadAfterLink();

    /**
     * @brief Whether the identity a link wrote signed the account's device list it wrote with it.
     *
     * Asked before the new device tells the old one it is done, so a device never goes on the
     * list without the account's key. What the link wrote is removed when it did not.
     */
    bool transferredIdentityValid();

    /** @brief Names this device to the server again (the list changed with this one on it). */
    void sendHelloAgain();

signals:
    /** @brief Identity and prekeys are provisioned and uploaded, and this device is linked. */
    void identityReady();

    /**
     * @brief The server answered DEVICE_HELLO, or a published first list made this device linked.
     * @param state Where this device stands now.
     */
    void deviceStateChanged(synapsys::controller::DmIdentityController::DeviceState state);

    /**
     * @brief This device is not on the account's list: the link page.
     * @param removed true when it was on it before (removed by another device): what it had for
     *        the account is erased or moved aside already, the vault and this device's own file
     *        kept, so it can be linked again at once; false for a device new to the account.
     */
    void deviceUnlinked(bool removed);

    /**
     * @brief The server holds no device list for an account this device saw one for, or other
     *        identity keys a first device may not replace: nothing is published; the user may start over.
     */
    void deviceListLost();

    /**
     * @brief Start over is through: this device's first list is taken, and it is the account's only one.
     *        The server dropped the backup codes with it: new ones are made now.
     */
    void startedOver();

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

    /**
     * @brief Whether the account's backup codes wrap its code key on the server.
     *
     * From a linked HELLO answer that says so, a set of codes whose wraps
     * went, and Start over (the server drops them with the old keys).
     *
     * @param present false while codes work only on a device already linked.
     */
    void codeWrapsReported(bool present);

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

    /** @brief See deviceState(). */
    DeviceState deviceState_ = DeviceState::Unknown;

    /** @brief See maxDevices(). */
    int maxDevices_ = 5;

    /** @brief DEVICE_HELLO went on this connection. */
    bool helloSent_ = false;

    /** @brief identityReady() was said for this login. */
    bool readyEmitted_ = false;

    /** @brief A HELLO refused with SERVER_BUSY was asked again on this connection. */
    bool busyRetried_ = false;

    /** @brief How long before a HELLO refused with SERVER_BUSY is asked again. */
    static constexpr int kBusyRetryMs = 800;

    /** @brief The own list is being fetched to decide whether this unlinked device was removed. */
    bool checkingRemoval_ = false;

    /** @brief The version of the last own list that named this device, for that decision. */
    quint32 removalSince_ = 0;

    /** @brief A HELLO was asked again because the fetched list still names this device. */
    bool helloAgainForList_ = false;

    /** @brief The verified own list this device was linked on in this session, if any. */
    std::optional<quint32> linkedVersion_;

    /** @brief A first device held back: see deviceListLost(). */
    bool blockedFirst_ = false;

    /** @brief Start over was sent: its answer (first) publishes, whatever list was held. */
    bool startingOver_ = false;

    /** @brief The first list this device published and waits to hear taken. */
    std::optional<network::DeviceList> publishingFirst_;

    /** @brief Answers DEVICE_HELLO and the first list's publication. */
    void onDeviceFrame(Magic magic, const QJsonObject& obj);

    /** @brief Sends DEVICE_HELLO once per connection, when the vault is open and no password change holds it. */
    void sendHello();

    /** @brief The account has no list: keys, prekeys, then the first list. */
    void becomeFirst();

    /** @brief On the list: verify and keep it, prekeys, and identityReady(). */
    void becomeLinked(const QJsonObject& hello);

    /** @brief Says identityReady() once per login, with what follows it. */
    void announceReady();

    /** @brief Not on the list: new (link page), or on a list once (the own list is fetched to decide). */
    void becomeUnlinked();

    /** @brief The own list fetched for an unlinked device that was on a list: erase, quarantine or neither. */
    void onOwnListForRemoval(const QJsonObject& answer);

    /**
     * @brief DEVICE_REMOVED ended the connection: erase on a newer own list without this device, else nothing.
     *
     * Anything short of an erase is left to the next HELLO's answer, which fetches the list then.
     * @param listJson The list the server passed on with it, used when the account's key signed it.
     */
    void onRemovedWhileConnected(const QJsonObject& listJson);

    /**
     * @brief Gives up what this device holds for the account, keeping the vault and its own file.
     * @param erase true to delete it (confirmed by the account's key), false to move it into quarantine.
     */
    void giveUpAccountMaterial(bool erase);

    /** @brief Takes up the identity on disk when it is not the one in the session (a link brought it). @return Whether it was replaced. */
    bool reloadIdentityIfReplaced();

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
     * @brief A fresh set of codes was taken: their wraps went with them, or are made now.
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

    /** @brief Sends the held codes' wraps once this device is linked and holds the code key. */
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

    /** @brief The last fire-and-forget vault write on a worker (none now; a password change still waits on it). */
    QFuture<void> vaultWork_;

    /** @brief Account the pending backup codes belong to. */
    QString     pendingCodesAccountId_;

    /**
     * @brief Plaintext backup codes, held only until their wraps of the code key are made.
     *
     * Never persisted; held in memory only.
     */
    QStringList pendingBackupCodes_;

    /** @brief The server's id of that set (AccountSecurity::lastCodeSetId()), sent with its wraps. */
    QByteArray pendingCodesSetId_;
    std::function<QJsonObject()> gateSource_;

    /**
     * @brief Which recovery is waiting on the server, if any.
     *
     * Both flows end in the same recoverySuccessful signal and then do opposite
     * things, so this is what tells them apart.
     */
    enum class PendingRecovery {
        None,       ///< Nothing is in flight.
        BackupCode, ///< A backup-code recovery, which keeps the history (CodeRecoveryController).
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