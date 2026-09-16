#include "DmIdentityController.h"

#include <QDebug>
#include <sodium.h>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/DmIdentityService.h"
#include "src/controllers/MessageController.h"
#include "src/utils/AuthUtils.h"

using synapsys::network::DmIdentityService;
using synapsys::network::PrekeyService;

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
}

void DmIdentityController::ensureDmIdentity(const QString& accountId, QString plaintextPassword, bool isNewAccount) {
    QString password = plaintextPassword;
    plaintextPassword.fill(QChar(u'0'));
    plaintextPassword.clear();

    if (accountId.isEmpty() || password.isEmpty()) {
        password.fill(QChar(u'0'));
        return;
    }

    if (!isNewAccount) {
        std::string passwordHash = hashPassword(password.toStdString());
        password = QString::fromStdString(passwordHash);
    }

    try {
        const bool isFirstTimeIdentity = !DmIdentityService::exists(accountId);

        DmIdentityService::Identity identity = isFirstTimeIdentity
            ? DmIdentityService::generateAndStore(accountId, password)
            : DmIdentityService::load(accountId, password);

        session_->setDmIdentity(accountId, password, session::DmIdentity{
            identity.dhPublicKey,
            identity.dhPrivateKey,
            identity.signPublicKey,
            identity.signPrivateKey
        });

        socketManager_->uploadDmIdentityKeys(
            QString::fromLatin1(session_->dmIdentity().dhPublicKey.toHex()),
            session_->dmIdentity().signPublicKey
        );

        ensurePrekeys(accountId, password, isFirstTimeIdentity);

        password.fill(QChar(u'0'));
        emit identityReady();
    } catch (const std::exception& e) {
        password.fill(QChar(u'0'));
        qWarning() << "DM identity setup failed:" << e.what();
        emit identityFailed(QString::fromUtf8(e.what()));
    }
}

void DmIdentityController::ensurePrekeys(const QString& accountId, const QString& password, bool isFirstTimeIdentity) {
    try {
        if (isFirstTimeIdentity || !PrekeyService::exists(accountId)) {
            prekeyBundle_.currentSpk     = PrekeyService::generateSignedPrekey(session_->dmIdentity().signPrivateKey);
            prekeyBundle_.oneTimePrekeys = PrekeyService::generateOneTimePrekeys();
        } else {
            prekeyBundle_ = PrekeyService::load(accountId, password);
            if (PrekeyService::needsRotation(prekeyBundle_.currentSpk)) {
                prekeyBundle_.previousSpk = prekeyBundle_.currentSpk;
                prekeyBundle_.currentSpk  = PrekeyService::generateSignedPrekey(session_->dmIdentity().signPrivateKey);
            }
        }

        PrekeyService::store(accountId, password, prekeyBundle_);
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
    PrekeyService::store(session_->dmAccountId(), session_->dmStoragePassword(), prekeyBundle_);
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
        || session_->dmStoragePassword().isEmpty()) {
        return;
    }

    auto fresh = PrekeyService::generateOneTimePrekeys(PrekeyService::kOpkBatchSize - count);
    prekeyBundle_.oneTimePrekeys += fresh;
    PrekeyService::store(session_->dmAccountId(), session_->dmStoragePassword(), prekeyBundle_);
    socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, fresh);
}

} // namespace synapsys::controller
