#include "DmIdentityController.h"

#include <QDebug>
#include <QScopeGuard>
#include <sodium.h>
#include <algorithm>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/DmIdentityService.h"
#include "src/network/LocalVault.h"
#include "src/controllers/MessageController.h"

using synapsys::network::DmIdentityService;
using synapsys::network::PrekeyService;
using synapsys::network::LocalVault;

namespace synapsys::controller {

DmIdentityController::DmIdentityController(
    session::ClientSession* session,
    MessageController*      messageController,
    network::SocketManager* socketManager,
    QObject*                parent
)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      socketManager_(socketManager)
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
}

void DmIdentityController::connectSignals() {
    connect(messageController_, &MessageController::prekeyCountReceived,
        this, &DmIdentityController::onPrekeyCountReceived);
    connect(messageController_, &MessageController::updateSuccessful,
        this, &DmIdentityController::onProfileUpdateSucceeded);
    connect(messageController_, &MessageController::updateFailed,
        this, &DmIdentityController::onProfileUpdateFailed);
    connect(messageController_, &MessageController::recoverySuccessful,
        this, &DmIdentityController::onRecoverySucceeded);
    connect(messageController_, &MessageController::recoveryFailed,
        this, &DmIdentityController::onRecoveryFailed);
    connect(messageController_, &MessageController::passwordChangeCompleted,
        this, &DmIdentityController::onPasswordChangeCompleted);

    // The codes are made by SocketManager, which hands them on once the
    // server has taken their verifiers.
    connect(socketManager_, &network::SocketManager::backupCodesIssued,
        this, &DmIdentityController::onBackupCodesRegenerated);
}

// --- Password changes ---

void DmIdentityController::onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret) {
    pendingOldSecret_ = oldSecret;
    pendingNewSecret_ = newSecret;
}

void DmIdentityController::onProfileUpdateSucceeded() {
    // updateSuccessful also fires for username and avatar changes, which have
    // no secrets attached and nothing to re-wrap.
    if (pendingOldSecret_.isEmpty() || pendingNewSecret_.isEmpty()) return;

    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty()) {
        forgetPendingPasswordChange();
        return;
    }

    try {
        LocalVault::rekey(accountId, pendingOldSecret_, pendingNewSecret_);
    } catch (const std::exception& e) {
        // The master key itself is untouched, so this session keeps working;
        // the next login is the one that would fail.
        qWarning() << "DM: password changed on the server but the local vault could not be"
                   << "re-wrapped:" << e.what();
    }
    forgetPendingPasswordChange();
}

void DmIdentityController::onProfileUpdateFailed() {
    forgetPendingPasswordChange();
}

void DmIdentityController::forgetPendingPasswordChange() {
    pendingOldSecret_.fill(QChar(u'0'));
    pendingOldSecret_.clear();
    pendingNewSecret_.fill(QChar(u'0'));
    pendingNewSecret_.clear();
}

// --- Backup-code wraps ---

void DmIdentityController::onBackupCodesAvailable(const QString& accountId, const QStringList& codes) {
    if (accountId.isEmpty() || codes.isEmpty()) return;

    pendingCodesAccountId_ = accountId;
    pendingBackupCodes_    = codes;

    applyPendingBackupCodeWraps();
}

void DmIdentityController::onBackupCodesRegenerated(const QStringList& codes) {
    onBackupCodesAvailable(session_->dmAccountId(), codes);
}

void DmIdentityController::applyPendingBackupCodeWraps() {
    if (pendingBackupCodes_.isEmpty()) return;

    // Runs from both paths and does nothing until the second arrives:
    // registration and DM provisioning complete in no guaranteed order.
    if (session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty()) return;
    if (session_->dmAccountId() != pendingCodesAccountId_) return;

    try {
        LocalVault::setBackupCodeWraps(session_->dmAccountId(), session_->dmMasterKey(),
                                       pendingBackupCodes_);
    } catch (const std::exception& e) {
        // Not fatal: the account works, it just cannot keep its DM history
        // through a backup-code recovery.
        qWarning() << "DM: could not write backup-code wraps:" << e.what()
                   << "- backup-code recovery will not preserve local DM material.";
    }

    pendingCodesAccountId_.clear();
    for (QString& code : pendingBackupCodes_) code.fill(QChar(u'0'));
    pendingBackupCodes_.clear();
}

// --- Recovery ---

void DmIdentityController::onBackupCodeRecoverySubmitted(const QString& accountId,
                                                         const QString& code,
                                                         const QString& newSecret)
{
    pendingRecovery_          = PendingRecovery::BackupCode;
    pendingRecoveryAccountId_ = accountId;
    pendingRecoveryCode_      = code;
    pendingRecoveryNewSecret_ = newSecret;
}

void DmIdentityController::onSeedPhraseRecoverySubmitted(const QString& accountId) {
    pendingRecovery_          = PendingRecovery::SeedPhrase;
    pendingRecoveryAccountId_ = accountId;
}

void DmIdentityController::onRecoverySucceeded() {
    const PendingRecovery kind = pendingRecovery_;
    const QString accountId    = pendingRecoveryAccountId_;

    if (kind == PendingRecovery::None || accountId.isEmpty()) {
        forgetPendingRecovery();
        return;
    }

    // Only this server's vault is this server's recovery to act on: what it
    // says succeeded must not purge or re-wrap one this device keeps for
    // another server.
    if (LocalVault::exists(accountId)
        && LocalVault::boundServer(accountId) != LocalVault::serverTag(socketManager_->currentServerIdentityKey())) {
        qWarning() << "DM: the recovered account's vault on this device belongs to another server; left as it is.";
        forgetPendingRecovery();
        return;
    }

    if (kind == PendingRecovery::SeedPhrase) {
        // The nuclear option, working as intended. The account is back; the DM
        // material on this device is not, because that is what this path is.
        const int removed = LocalVault::purge(accountId);
        qInfo() << "DM: seed-phrase recovery - purged" << removed
                << "local file(s). A new identity will be generated at next login.";
        forgetPendingRecovery();
        return;
    }

    try {
        LocalVault::recoverWithBackupCode(accountId, pendingRecoveryCode_, pendingRecoveryNewSecret_);
        qInfo() << "DM: backup-code recovery - local key material re-wrapped under the new password.";
    } catch (const std::exception& e) {
        // Expected on a device that never held this account's vault. The next login
        // resets and regenerates.
        qWarning() << "DM: backup-code recovery could not reopen the local vault:" << e.what()
                   << "- local DM material will be discarded at next login.";
    }

    forgetPendingRecovery();
}

void DmIdentityController::onRecoveryFailed() {
    forgetPendingRecovery();
}

void DmIdentityController::forgetPendingRecovery() {
    pendingRecovery_ = PendingRecovery::None;
    pendingRecoveryAccountId_.clear();
    pendingRecoveryCode_.fill(QChar(u'0'));
    pendingRecoveryCode_.clear();
    pendingRecoveryNewSecret_.fill(QChar(u'0'));
    pendingRecoveryNewSecret_.clear();
}

void DmIdentityController::ensureDmIdentity(const QString& accountId, QString storageSecret, QByteArray deviceKey) {
    // Whatever way this ends, nothing it was handed outlives it.
    const auto forgetSecrets = qScopeGuard([&storageSecret, &deviceKey] {
        storageSecret.fill(QChar(u'0'));
        storageSecret.clear();
        if (!deviceKey.isEmpty()) {
            deviceKey.detach();
            sodium_memzero(deviceKey.data(), static_cast<size_t>(deviceKey.size()));
            deviceKey.clear();
        }
    });

    if (accountId.isEmpty() || (storageSecret.isEmpty() && deviceKey.isEmpty())) return;

    // The account id is the server's to name, and names this device's files
    // for it. A vault this device keeps for another server's account is not
    // this server's to open, nor to set aside when it does not open; one
    // that records no server is nobody's to open.
    const QString serverTag = LocalVault::serverTag(socketManager_->currentServerIdentityKey());
    if (serverTag.isEmpty() || (LocalVault::exists(accountId) && LocalVault::boundServer(accountId) != serverTag)) {
        qWarning() << "DM: the vault for account" << accountId << "belongs to another server; not opened.";
        emit identityFailed(QStringLiteral("VAULT_OF_ANOTHER_SERVER"));
        return;
    }

    try {
        LocalVault::Unlocked vault;
        if (!storageSecret.isEmpty()) {
            vault = LocalVault::unlock(accountId, storageSecret, serverTag);

            // Remembered on this device: from now on its key opens the vault
            // without the password. Not fatal if it cannot be written; the
            // next start then asks for the password.
            if (!deviceKey.isEmpty()) {
                try {
                    LocalVault::setDeviceWrap(accountId, vault.masterKey, deviceKey);
                } catch (const std::exception& e) {
                    qWarning() << "DM: could not add the remembered login's wrap:" << e.what();
                }
            }
        } else {
            // A remembered login opens what is there or nothing: without the
            // password there is no starting over.
            vault.masterKey = LocalVault::unlockWithDeviceKey(accountId, deviceKey);
            if (vault.masterKey.size() != crypto_secretbox_KEYBYTES) {
                qWarning() << "DM: the remembered login's key does not open the vault for account" << accountId;
                emit identityFailed(QStringLiteral("DEVICE_KEY_REJECTED"));
                return;
            }
        }

        if (vault.reset) {
            qWarning() << "DM: local key material for this account could not be unlocked and was"
                       << "set aside (" << vault.discarded << "files). A new identity follows;"
                       << "peers will see a changed fingerprint.";
        }

        const bool isFirstTimeIdentity = !DmIdentityService::exists(accountId);

        DmIdentityService::Identity identity = isFirstTimeIdentity
            ? DmIdentityService::generateAndStore(accountId, vault.masterKey)
            : DmIdentityService::load(accountId, vault.masterKey);

        session_->setDmIdentity(accountId, vault.masterKey, session::DmIdentity{
            identity.dhPublicKey,
            identity.dhPrivateKey,
            identity.signPublicKey,
            identity.signPrivateKey
        });

        // Held back while the password has to change; see onPasswordChangeCompleted().
        if (!messageController_->passwordChangeRequired())
            socketManager_->uploadDmIdentityKeys(
                QString::fromLatin1(session_->dmIdentity().dhPublicKey.toHex()),
                session_->dmIdentity().signPublicKey
            );

        ensurePrekeys(accountId, vault.masterKey, isFirstTimeIdentity);
        applyPendingBackupCodeWraps();

        emit identityReady();

        // Said once everything is up: what this device had for the account
        // was set aside, and the people it talked to will see a new key.
        if (vault.reset) emit identityReplaced(vault.discarded);
    } catch (const std::exception& e) {
        qWarning() << "DM identity setup failed:" << e.what();
        emit identityFailed(QString::fromUtf8(e.what()));
    }
}

void DmIdentityController::ensurePrekeys(const QString& accountId, const QByteArray& masterKey, bool isFirstTimeIdentity) {
    try {
        if (isFirstTimeIdentity || !PrekeyService::exists(accountId)) {
            prekeyBundle_.currentSpk     = PrekeyService::generateSignedPrekey(session_->dmIdentity().signPrivateKey);
            prekeyBundle_.oneTimePrekeys = PrekeyService::generateOneTimePrekeys();
        } else {
            prekeyBundle_ = PrekeyService::load(accountId, masterKey);
            if (PrekeyService::needsRotation(prekeyBundle_.currentSpk)) {
                prekeyBundle_.previousSpk = prekeyBundle_.currentSpk;
                prekeyBundle_.currentSpk  = PrekeyService::generateSignedPrekey(session_->dmIdentity().signPrivateKey);
            }
        }

        PrekeyService::store(accountId, masterKey, prekeyBundle_);
        if (!messageController_->passwordChangeRequired())
            socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, prekeyBundle_.oneTimePrekeys);
    } catch (const std::exception& e) {
        qWarning() << "Prekey setup failed:" << e.what();
        // Not rethrown: identity is already installed and usable, and the next prekey
        // count or login retries replenishment.
    }
}

QByteArray DmIdentityController::signedPrekeyPrivateKey(qint64 spkKeyId) const {
    if (prekeyBundle_.currentSpk.keyId == spkKeyId)  return prekeyBundle_.currentSpk.privateKey;
    if (prekeyBundle_.previousSpk.keyId == spkKeyId) return prekeyBundle_.previousSpk.privateKey;
    return QByteArray();
}

QByteArray DmIdentityController::oneTimePrekeyPrivateKey(qint64 opkKeyId) const {
    for (const auto& opk : prekeyBundle_.oneTimePrekeys) {
        if (opk.keyId == opkKeyId) return opk.privateKey;
    }
    return QByteArray();
}

bool DmIdentityController::claimHandshake(qint64 spkKeyId, const QByteArray& ephemeralPublicKey) {
    PrekeyService::SignedPrekey* spk = nullptr;
    if (prekeyBundle_.currentSpk.keyId == spkKeyId)       spk = &prekeyBundle_.currentSpk;
    else if (prekeyBundle_.previousSpk.keyId == spkKeyId) spk = &prekeyBundle_.previousSpk;
    if (!spk || ephemeralPublicKey.isEmpty()) return false;

    const QString name = QString::fromLatin1(ephemeralPublicKey.toHex());
    if (spk->answered.contains(name)) return false;

    spk->answered << name;
    while (spk->answered.size() > PrekeyService::kMaxAnsweredRequests) spk->answered.removeFirst();

    // Written before the request is answered: one answered and then lost to
    // a crash would be answered again.
    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
    return true;
}

void DmIdentityController::consumeOneTimePrekey(qint64 opkKeyId) {
    PrekeyService::consumeOneTimePrekey(prekeyBundle_, opkKeyId);
    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
}

void DmIdentityController::onPasswordChangeCompleted() {
    if (session_->dmAccountId().isEmpty() || session_->dmIdentity().dhPublicKey.isEmpty()) return;

    socketManager_->uploadDmIdentityKeys(
        QString::fromLatin1(session_->dmIdentity().dhPublicKey.toHex()),
        session_->dmIdentity().signPublicKey
    );
    socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, prekeyBundle_.oneTimePrekeys);
}

void DmIdentityController::clearLocalPrekeys() {
    for (auto& opk : prekeyBundle_.oneTimePrekeys) {
        if (!opk.privateKey.isEmpty()) {
            sodium_memzero(opk.privateKey.data(), static_cast<size_t>(opk.privateKey.size()));
        }
    }

    if (!prekeyBundle_.currentSpk.privateKey.isEmpty()) {
        sodium_memzero(prekeyBundle_.currentSpk.privateKey.data(),
                        static_cast<size_t>(prekeyBundle_.currentSpk.privateKey.size()));
    }
    if (!prekeyBundle_.previousSpk.privateKey.isEmpty()) {
        sodium_memzero(prekeyBundle_.previousSpk.privateKey.data(),
                        static_cast<size_t>(prekeyBundle_.previousSpk.privateKey.size()));
    }

    prekeyBundle_ = PrekeyService::PrekeyBundle();
    lastReplenish_.invalidate();
}

void DmIdentityController::onPrekeyCountReceived(int count) {
    static constexpr int kReplenishThreshold = 20;

    // A count from the server: below zero it would ask for more keys than a batch holds.
    count = std::clamp(count, 0, PrekeyService::kOpkBatchSize);
    if (count >= kReplenishThreshold
        || messageController_->passwordChangeRequired()
        || session_->dmAccountId().isEmpty()
        || session_->dmMasterKey().isEmpty()) {
        return;
    }

    // The same low count again, or one counted before the last upload landed:
    // what that upload brought is all it needs.
    if (lastReplenish_.isValid() && lastReplenish_.elapsed() < kReplenishQuietMs) return;
    lastReplenish_.start();

    auto fresh = PrekeyService::generateOneTimePrekeys(PrekeyService::kOpkBatchSize - count);
    prekeyBundle_.oneTimePrekeys += fresh;

    // Newest last: whatever is over the cap is the oldest, the keys most
    // likely taken long ago by a peer who never wrote.
    auto& kept = prekeyBundle_.oneTimePrekeys;
    if (kept.size() > kMaxLocalOneTimePrekeys) {
        const qsizetype drop = kept.size() - kMaxLocalOneTimePrekeys;
        for (qsizetype i = 0; i < drop; ++i)
            if (!kept[i].privateKey.isEmpty())
                sodium_memzero(kept[i].privateKey.data(), static_cast<size_t>(kept[i].privateKey.size()));
        kept.remove(0, drop);
    }

    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
    socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, fresh);
}

} // namespace synapsys::controller
