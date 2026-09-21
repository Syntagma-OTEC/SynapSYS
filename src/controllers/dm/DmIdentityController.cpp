#include "DmIdentityController.h"

#include <QDebug>
#include <sodium.h>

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
    connect(messageController_, &MessageController::backupCodesRegenerated,
        this, &DmIdentityController::onBackupCodesRegenerated);
}

// ---------------------------------------------------------------------------
// Password changes
// ---------------------------------------------------------------------------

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

// ---------------------------------------------------------------------------
// Backup-code wraps
// ---------------------------------------------------------------------------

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

    // The vault has to be open, and it has to be the right account's. Either
    // can still be false here: registration and DM provisioning complete in no
    // guaranteed order, so this runs from both and does nothing until the
    // second one arrives.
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

// ---------------------------------------------------------------------------
// Recovery
// ---------------------------------------------------------------------------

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
        // Expected on a device that never held this account's vault, and for an
        // account registered before backup-code wraps existed. The next login
        // resets and regenerates; nothing here makes that worse.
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

void DmIdentityController::ensureDmIdentity(const QString& accountId, QString storageSecret) {
    if (accountId.isEmpty() || storageSecret.isEmpty()) {
        storageSecret.fill(QChar(u'0'));
        return;
    }

    try {
        const LocalVault::Unlocked vault = LocalVault::unlock(accountId, storageSecret);
        storageSecret.fill(QChar(u'0'));
        storageSecret.clear();

        if (vault.reset) {
            qWarning() << "DM: local key material for this account could not be unlocked and was"
                       << "discarded (" << vault.discarded << "files). A new identity follows;"
                       << "peers will see a changed fingerprint.";
        } else if (vault.discarded > 0) {
            qWarning() << "DM: discarded" << vault.discarded << "unreadable store file(s) during migration.";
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

        socketManager_->uploadDmIdentityKeys(
            QString::fromLatin1(session_->dmIdentity().dhPublicKey.toHex()),
            session_->dmIdentity().signPublicKey
        );

        ensurePrekeys(accountId, vault.masterKey, isFirstTimeIdentity);
        applyPendingBackupCodeWraps();

        emit identityReady();
    } catch (const std::exception& e) {
        storageSecret.fill(QChar(u'0'));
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
        socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, prekeyBundle_.oneTimePrekeys);
    } catch (const std::exception& e) {
        qWarning() << "Prekey setup failed:" << e.what();
        // Deliberately not rethrown: identity is already installed on the
        // session and usable even if prekey provisioning had trouble — the
        // next onPrekeyCountReceived / login cycle can retry replenishment.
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

void DmIdentityController::consumeOneTimePrekey(qint64 opkKeyId) {
    PrekeyService::consumeOneTimePrekey(prekeyBundle_, opkKeyId);
    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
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
}

void DmIdentityController::onPrekeyCountReceived(int count) {
    static constexpr int kReplenishThreshold = 20;
    if (count >= kReplenishThreshold
        || session_->dmAccountId().isEmpty()
        || session_->dmMasterKey().isEmpty()) {
        return;
    }

    auto fresh = PrekeyService::generateOneTimePrekeys(PrekeyService::kOpkBatchSize - count);
    prekeyBundle_.oneTimePrekeys += fresh;
    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
    socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, fresh);
}

} // namespace synapsys::controller
