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
