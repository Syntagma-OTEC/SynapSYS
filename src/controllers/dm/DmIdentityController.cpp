#include "DmIdentityController.h"

#include <QDebug>
#include <QFutureWatcher>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QScopeGuard>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <sodium.h>
#include <algorithm>
#include <memory>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/DmHistoryStore.h"
#include "src/network/DmIdentityService.h"
#include "src/network/LocalVault.h"
#include "src/network/VaultRotation.h"
#include "src/network/GifFavorites.h"
#include "src/network/FavouriteChannels.h"
#include "src/network/NotifySettings.h"
#include "src/network/MemberNotes.h"
#include "src/network/SavedMessages.h"
#include "src/network/FirstContactStore.h"
#include "src/network/KeyLogStore.h"
#include "src/network/AccountKeys.h"
#include "src/network/CodeWraps.h"
#include "src/network/DeviceIdentity.h"
#include "src/network/DeviceList.h"
#include "src/network/DmConversationState.h"
#include "src/network/DmSessionStore.h"
#include "src/controllers/dm/DeviceRemoval.h"
#include "src/controllers/dm/DmWire.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include "src/controllers/MessageController.h"

using synapsys::network::DmIdentityService;
using synapsys::network::PrekeyService;
using synapsys::network::LocalVault;
using synapsys::network::VaultRotation;

namespace synapsys::controller {

namespace {
    /** @brief Overwrites a secret held in a string, then empties it. */
    void wipeString(QString& secret) {
        if (!secret.isEmpty()) {
            secret.detach();
            sodium_memzero(secret.data(), static_cast<size_t>(secret.size()) * sizeof(QChar));
        }
        secret.clear();
    }

    /** @brief Overwrites key material, then empties it. */
    void wipeBytes(QByteArray& bytes) {
        if (!bytes.isEmpty()) {
            bytes.detach();
            sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
        }
        bytes.clear();
    }

    /** @brief Overwrites every key in a list, then empties it. */
    void wipeKeys(QList<QByteArray>& keys) {
        for (QByteArray& key : keys) wipeBytes(key);
        keys.clear();
    }

    /** @brief What opening the vault on a worker found. */
    struct OpenedVault {
        QByteArray masterKey;
        QList<QByteArray> oldKeys;   ///< See LocalVault::Unlocked::oldKeys.
        bool reset = false;          ///< See LocalVault::Unlocked::reset.
        int discarded = 0;           ///< See LocalVault::Unlocked::discarded.
        bool erased = false;         ///< See LocalVault::Unlocked::erased.
        bool deviceRejected = false; ///< The remembered login's key opened nothing.
        bool firstTime = false;      ///< The identity was made just now.
        DmIdentityService::Identity identity;
        network::DeviceIdentity::Device device; ///< This device's id, key, name and platform for the account.
        bool deviceRenewed = false;  ///< A device file from before device keys was replaced: a new device.
        QString error;               ///< Set when it failed.
    };

    /**
     * @brief Opens the vault and the identity in it, off the UI thread.
     *
     * Argon2id holds a thread for a good part of a second, more on a slow
     * machine. One at a time: two logins in quick succession must not each
     * make an identity for the same account.
     */
    OpenedVault openVault(const QString& accountId, const QString& serverTag,
                          const QString& storageSecret, const QByteArray& deviceKey, bool eraseUnreadable)
    {
        static QMutex oneAtATime;
        const QMutexLocker locked(&oneAtATime);

        OpenedVault out;
        try {
            if (!storageSecret.isEmpty()) {
                const LocalVault::Unlocked vault = LocalVault::unlock(accountId, storageSecret, serverTag, eraseUnreadable);
                out.masterKey = vault.masterKey;
                out.oldKeys = vault.oldKeys;
                out.reset = vault.reset;
                out.discarded = vault.discarded;
                out.erased = vault.erased;

                // Remembered on this device: from now on its key opens the vault
                // without the password. Not fatal if it cannot be written; the
                // next start then asks for the password.
                if (!deviceKey.isEmpty()) {
                    try {
                        LocalVault::setDeviceWrap(accountId, out.masterKey, deviceKey);
                    } catch (const std::exception& e) {
                        qWarning() << "DM: could not add the remembered login's wrap:" << e.what();
                    }
                }
            } else {
                // A remembered login opens what is there or nothing: without the
                // password there is no starting over.
                out.masterKey = LocalVault::unlockWithDeviceKey(accountId, deviceKey);
                if (out.masterKey.size() != crypto_secretbox_KEYBYTES) {
                    wipeBytes(out.masterKey);
                    out.deviceRejected = true;
                    return out;
                }
                out.oldKeys = LocalVault::oldKeysFor(accountId, out.masterKey);
            }

            // A rotation still sealing again: what it has not reached yet,
            // the identity perhaps, opens under the key it names.
            LocalVault::holdKeys(out.masterKey, out.oldKeys);

            // Backup codes wrapped the master key until 17d-3; they open the code key on the server now.
            if (const int dropped = LocalVault::dropBackupCodeWraps(accountId); dropped > 0)
                qInfo() << "DM: removed" << dropped << "backup-code wrap(s) of the local key from before recovery on any device";

            out.firstTime = !DmIdentityService::exists(accountId);
            out.identity = out.firstTime ? DmIdentityService::generateAndStore(accountId, out.masterKey)
                                         : DmIdentityService::load(accountId, out.masterKey);

            // Linked devices (17d): sessions from before them cannot work and go, keeping what they had
            // agreed; then this device's own id, made once. One that will not open is never made anew.
            const int dropped = network::DmConversationState::adoptLegacySessions(accountId, out.masterKey);
            if (dropped > 0) qInfo() << "DM: dropped" << dropped << "session file(s) from before linked devices";

            out.device = network::DeviceIdentity::loadOrCreate(accountId, out.masterKey, &out.deviceRenewed);
            if (!out.device.isValid()) throw std::runtime_error("this device's file for the account does not open");
        } catch (const std::exception& e) {
            wipeBytes(out.masterKey);
            wipeKeys(out.oldKeys);
            out.error = QString::fromUtf8(e.what());
        }
        return out;
    }
}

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

    connect(messageController_, &MessageController::deviceFrame, this, &DmIdentityController::onDeviceFrame);

    // Removed while connected: the session ends with the server's word. What it held goes only on a
    // newer list signed by the account's key without this device; otherwise it is moved aside.
    connect(messageController_, &MessageController::deviceRemovedReceived, this, &DmIdentityController::onRemovedWhileConnected);

    // The account has keys the server will not let this first device replace: it has devices, or had.
    connect(messageController_, &MessageController::deviceRefusal, this, [this](const QString& code, const QJsonObject&) {
        if (code != QLatin1String("KEYS_EXIST") || deviceState_ != DeviceState::First || startingOver_) return;
        qWarning() << "DM: the account already has other identity keys; not replacing them";
        publishingFirst_.reset();
        if (!blockedFirst_) {
            blockedFirst_ = true;
            emit deviceListLost();
        }
    });

    // A device is named once per connection; the next one names it again.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, [this] {
        helloSent_ = false;
        busyRetried_ = false;
        helloAgainForList_ = false;
        checkingRemoval_ = false;
        blockedFirst_ = false;
        startingOver_ = false;
        publishingFirst_.reset();
        deviceState_ = DeviceState::Unknown;
        session_->setDmDeviceLinked(false);
    });

    // The codes are made by SocketManager, which hands them on once the
    // server has taken their verifiers.
    connect(socketManager_, &network::SocketManager::backupCodesIssued,
        this, &DmIdentityController::onBackupCodesRegenerated);

    // A password change whose connection ended never got its answer on it:
    // a later reply is to something else (a picture, a name). Both wraps stay
    // and the next login with a password keeps the one it opens.
    connect(socketManager_, &network::SocketManager::connectionEnded,
        this, &DmIdentityController::forgetPendingPasswordChange);
}

void DmIdentityController::resetPending(bool keepCodes) {
    // Whatever is still being opened belongs to the session that ended.
    ++openRequest_;
    helloSent_ = false;
    readyEmitted_ = false;
    publishingFirst_.reset();
    deviceState_ = DeviceState::Unknown;
    linkedVersion_.reset();
    checkingRemoval_ = false;
    blockedFirst_ = false;
    startingOver_ = false;
    ++replaceRequest_;
    replacing_ = false;
    forgetPendingPasswordChange();
    forgetPendingRecovery();

    // The codes of the login that ended; a registration's wait for the sign-in that follows it.
    if (!keepCodes) {
        for (QString& code : pendingBackupCodes_) wipeString(code);
        pendingBackupCodes_.clear();
        pendingCodesAccountId_.clear();
        pendingCodesSetId_.clear();
    }
}

// --- Password changes ---

void DmIdentityController::onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret) {
    // The session holds the master key; the old password is not needed to reach it.
    Q_UNUSED(oldSecret)

    forgetPendingPasswordChange();
    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty() || session_->dmMasterKey().isEmpty() || newSecret.isEmpty()) return;

    // A new master key goes in next to the old one now, wrapped under the new
    // password on a worker (Argon2id), and the answer decides which of the
    // two stays. Until then, and if the answer never comes, both open the
    // vault, so whatever the server ends up holding, the next login opens it.
    passwordChangePending_ = true;
    const quint64 request = passwordRequest_;
    auto key = std::make_shared<QByteArray>(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    auto secret = std::make_shared<QString>(newSecret.constData(), newSecret.size());
    const QFuture<void> codesBefore = vaultWork_;
    const QFuture<void> replaceBefore = replaceWork_;

    auto* watcher = new QFutureWatcher<LocalVault::Rotation>(this);
    connect(watcher, &QFutureWatcher<LocalVault::Rotation>::finished, this, [this, watcher, request, accountId] {
        LocalVault::Rotation made = watcher->future().takeResult();
        watcher->deleteLater();
        const auto wipeMade = qScopeGuard([&made] { wipeBytes(made.newKey); });

        // Given up on meanwhile: both wraps stay, and the next login settles them.
        if (request != passwordRequest_ || !passwordChangePending_) return;

        if (made.wrapId.isEmpty()) {
            // The master key itself is untouched, so this session keeps
            // working; a login with the new password is the one that would fail.
            qWarning() << "DM: the local vault could not be wrapped under the new password.";
            forgetPendingPasswordChange();
            return;
        }

        // An empty key: no new one could be made, and the current one was
        // wrapped under the new password instead.
        pendingWrapId_ = made.wrapId;
        pendingNewKey_ = QByteArray(made.newKey.constData(), made.newKey.size());
        if (passwordAnswer_ != PasswordAnswer::None) settlePasswordChange(accountId);
    });
    watcher->setFuture(QtConcurrent::run([accountId, key, secret, codesBefore, replaceBefore] {
        // Codes still being wrapped wrap the key this replaces: they land
        // first, and go with it. A replacement of the local keys still
        // running ends first too, and its key is the one replaced here.
        QFuture<void> codes = codesBefore;
        codes.waitForFinished();
        QFuture<void> replacing = replaceBefore;
        replacing.waitForFinished();
        {
            QByteArray current = LocalVault::sealingKey(*key);
            wipeBytes(*key);
            *key = current;
        }

        LocalVault::Rotation made;
        try {
            made = LocalVault::beginRotation(accountId, *key, *secret, false);
        } catch (const std::exception& e) {
            // The request is on its way to the server regardless: the new
            // password must open the vault whatever the answer, so the key
            // that is there is wrapped under it, as before rotations.
            qWarning() << "DM: no new local key for the password change:" << e.what();
            try {
                made.wrapId = LocalVault::addPasswordWrap(accountId, *key, *secret);
            } catch (const std::exception& again) {
                qWarning() << "DM: could not add the new password's wrap:" << again.what();
            }
        }
        wipeBytes(*key);
        wipeString(*secret);
        return made;
    }));
}

void DmIdentityController::replaceLocalKeys(const QString& storageSecret) {
    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty() || session_->dmMasterKey().isEmpty() || storageSecret.isEmpty()) {
        emit localKeysReplaced(false, QStringLiteral("NO_VAULT"));
        return;
    }

    // One change of key at a time: a password change waiting for its answer
    // has a new key of its own in the vault.
    if (replacing_ || passwordChangePending_) {
        emit localKeysReplaced(false, QStringLiteral("BUSY"));
        return;
    }

    replacing_ = true;
    const quint64 request = ++replaceRequest_;
    auto key = std::make_shared<QByteArray>(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    auto secret = std::make_shared<QString>(storageSecret.constData(), storageSecret.size());

    struct Made {
        LocalVault::Rotation rotation;
        QString error;
    };
    const QFuture<void> codesBefore = vaultWork_;

    auto* watcher = new QFutureWatcher<Made>(this);
    connect(watcher, &QFutureWatcher<Made>::finished, this, [this, watcher, request, accountId] {
        Made made = watcher->future().takeResult();
        watcher->deleteLater();
        const auto wipeMade = qScopeGuard([&made] { wipeBytes(made.rotation.newKey); });

        // A logout since: the vault holds the new key, and the next login opens it.
        if (request != replaceRequest_ || session_->dmAccountId() != accountId) return;
        replacing_ = false;

        if (!made.error.isEmpty()) {
            emit localKeysReplaced(false, made.error);
            return;
        }

        // The backup codes stay: they wrap the account's code key, not this one.
        switchToKey(accountId, made.rotation.newKey);
        emit localKeysReplaced(true, QString());
    });
    const QFuture<Made> future = QtConcurrent::run([accountId, key, secret, codesBefore] {
        QFuture<void> codes = codesBefore;
        codes.waitForFinished();

        Made made;
        try {
            // The new wrap is made under this secret and the old ones go, so
            // it must be the password's: a mistyped one would lock the vault.
            QByteArray opened = LocalVault::openWithPassword(accountId, *secret);
            const bool matches = !opened.isEmpty() && LocalVault::keyId(opened) == LocalVault::keyId(*key);
            wipeBytes(opened);

            // A password change never answered may have reached the server:
            // its wrap must stay until a sign-in says which password holds.
            if (!matches) made.error = QStringLiteral("WRONG_PASSWORD");
            else if (LocalVault::hasPendingChange(accountId)) made.error = QStringLiteral("PENDING");
            else {
                made.rotation = LocalVault::beginRotation(accountId, *key, *secret, true);

                // Held at once, not when the answer reaches the UI: a copy of
                // the old key used meanwhile goes to the new one.
                LocalVault::holdKeys(made.rotation.newKey, { *key });
            }
        } catch (const std::exception& e) {
            qWarning() << "DM: could not replace the local keys:" << e.what();
            made.error = QString::fromUtf8(e.what());
        }
        wipeBytes(*key);
        wipeString(*secret);
        return made;
    });

    // A password change submitted meanwhile waits for it; see onPasswordChangeSubmitted().
    replaceWork_ = future;
    watcher->setFuture(future);
}

void DmIdentityController::switchToKey(const QString& accountId, const QByteArray& newKey) {
    if (accountId.isEmpty() || session_->dmAccountId() != accountId || newKey.isEmpty()) return;

    QByteArray oldKey(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    QList<QByteArray> oldKeys = LocalVault::oldKeysFor(accountId, newKey);

    // The session's key is one of them whatever the vault could be read for.
    if (!oldKeys.contains(oldKey)) oldKeys.prepend(QByteArray(oldKey.constData(), oldKey.size()));
    const auto wipeOld = qScopeGuard([&oldKey, &oldKeys] {
        wipeBytes(oldKey);
        wipeKeys(oldKeys);
    });

    // Held first: from here on anything sealed under the old key, by a worker
    // still holding a copy of it too, goes under the new one.
    LocalVault::holdKeys(newKey, oldKeys);
    session_->replaceDmMasterKey(newKey);

    network::DmHistoryStore::replaceKey(oldKey, newKey);
    network::GifFavorites::instance().replaceKey(newKey);
    network::FavouriteChannels::instance().replaceKey(newKey);
    network::NotifySettings::instance().replaceKey(newKey);
    network::MemberNotes::instance().replaceKey(newKey);
    network::SavedMessages::instance().replaceKey(newKey);
    network::FirstContactStore::instance().replaceKey(newKey);
    network::KeyLogStore::instance().replaceKey(newKey);

    emit masterKeyReplaced(accountId);

    VaultRotation::start(accountId, newKey, oldKeys);
}

void DmIdentityController::onProfileUpdateSucceeded() {
    // updateSuccessful also fires for username and avatar changes, which have
    // nothing to re-wrap: only the answer to a password change still waiting.
    // The answer names no request, so it is the password's only because
    // nothing else is out: the settings page lets one save run at a time and
    // the forced change sends nothing else.
    if (!passwordChangePending_) return;

    passwordAnswer_ = PasswordAnswer::Accepted;
    if (!pendingWrapId_.isEmpty()) settlePasswordChange(session_->dmAccountId());
}

void DmIdentityController::onProfileUpdateFailed() {
    if (!passwordChangePending_) return;

    passwordAnswer_ = PasswordAnswer::Refused;
    if (!pendingWrapId_.isEmpty()) settlePasswordChange(session_->dmAccountId());
}

void DmIdentityController::settlePasswordChange(const QString& accountId) {
    // Taken, the new key kept and the old wraps dropped; refused, the new key goes.
    const bool keep = passwordAnswer_ == PasswordAnswer::Accepted;
    bool settled = false;
    try {
        if (accountId.isEmpty()) {
        } else if (pendingNewKey_.isEmpty()) {
            // No new key was made: only which password wrap stays.
            LocalVault::settlePasswordWrap(accountId, pendingWrapId_, keep);
        } else {
            settled = LocalVault::settleRotation(accountId, pendingWrapId_, keep);
        }
    } catch (const std::exception& e) {
        // Left pending: the next login with the new password takes the new key.
        qWarning() << "DM: could not settle the vault's password wraps:" << e.what();
    }

    // The backup codes stay: they wrap the account's code key, not this one.
    if (keep && settled) switchToKey(accountId, pendingNewKey_);

    forgetPendingPasswordChange();
}

void DmIdentityController::forgetPendingPasswordChange() {
    ++passwordRequest_;
    passwordChangePending_ = false;
    passwordAnswer_ = PasswordAnswer::None;
    pendingWrapId_.clear();
    wipeBytes(pendingNewKey_);
}

// --- Backup-code wraps of the code key (17d-3) ---

void DmIdentityController::onBackupCodesAvailable(const QString& accountId, const QStringList& codes) {
    if (accountId.isEmpty() || codes.isEmpty()) return;

    for (QString& code : pendingBackupCodes_) wipeString(code);
    pendingCodesAccountId_ = accountId;
    pendingCodesSetId_ = socketManager_->lastCodeSetId();
    pendingBackupCodes_.clear();
    for (const QString& code : codes) pendingBackupCodes_.append(QString(code.constData(), code.size()));

    applyPendingBackupCodeWraps();
}

void DmIdentityController::onBackupCodesRegenerated(const QStringList& codes) {
    // Their wraps went with them (BACKUP_REGENERATE); held only when there was no code key to wrap yet.
    if (socketManager_->lastCodesCarriedWraps()) {
        emit codeWrapsReported(true);
        return;
    }
    onBackupCodesAvailable(session_->dmAccountId(), codes);
}

std::optional<network::CodeWraps::Material> DmIdentityController::codeMaterial(const network::AccountKeys::Keys* keys) const {
    const QString accountId = session_->dmAccountId();
    if (accountId.isEmpty() || session_->dmMasterKey().isEmpty() || session_->dmIdentity().signPrivateKey.isEmpty())
        return std::nullopt;

    // The pair held, or the one a removal is about to install.
    network::AccountKeys::Keys held;
    if (!keys) held = network::AccountKeys::load(accountId, session_->dmMasterKey());
    const network::AccountKeys::Keys& use = keys ? *keys : held;
    if (!use.isValid()) {
        held.wipe();
        return std::nullopt;
    }

    // The identity rides along: a recovering device holds it before it can read the log.
    const auto& own = session_->dmIdentity();
    const DmIdentityService::Identity identity{ own.dhPublicKey, own.dhPrivateKey, own.signPublicKey, own.signPrivateKey };

    network::CodeWraps::Material m;
    m.ck = QByteArray(use.ck.constData(), use.ck.size());
    m.ringPlain = network::CodeWraps::keyringPlaintext(use, &identity, gateSource_ ? gateSource_() : QJsonObject());
    m.version = use.version;
    m.serverKey = socketManager_->currentServerIdentityKey();
    m.userId = QString::number(session_->user().userId());
    held.wipe();
    if (!m.isValid()) {
        m.wipe();
        return std::nullopt;
    }
    return m;
}

void DmIdentityController::applyPendingBackupCodeWraps() {
    if (pendingBackupCodes_.isEmpty()) return;

    // Runs from every path and does nothing until all is there: the codes, the account open, this
    // device linked (CODE_WRAPS_SET is for linked devices) and its code key, which the first device
    // makes only once the server answered first.
    if (session_->dmAccountId().isEmpty() || session_->dmAccountId() != pendingCodesAccountId_) return;
    if (deviceState_ != DeviceState::Linked) return;
    std::optional<network::CodeWraps::Material> material = codeMaterial();
    if (!material) return;

    auto codes = std::make_shared<QStringList>();
    for (const QString& code : pendingBackupCodes_) codes->append(QString(code.constData(), code.size()));
    const QByteArray setId = std::exchange(pendingCodesSetId_, QByteArray());
    pendingCodesAccountId_.clear();
    for (QString& code : pendingBackupCodes_) wipeString(code);
    pendingBackupCodes_.clear();

    // On a worker: an Argon2id per code, eight of them, is seconds on a slow machine.
    auto held = std::make_shared<network::CodeWraps::Material>(*material);
    material->wipe();
    const quint64 request = openRequest_;
    auto* watcher = new QFutureWatcher<network::CodeWraps::Made>(this);
    connect(watcher, &QFutureWatcher<network::CodeWraps::Made>::finished, this, [this, watcher, request, setId] {
        const network::CodeWraps::Made made = watcher->future().result();
        watcher->deleteLater();
        if (request != openRequest_) return;

        // Not fatal: the account works, and its codes recover it on a device already linked.
        if (!made.ok) {
            qWarning() << "DM: the backup codes' wraps could not be made; they recover the account on a linked device only";
            return;
        }
        socketManager_->sendCodeWrapsSet(made.wraps, made.keyring, setId);
    });
    watcher->setFuture(QtConcurrent::run([codes, held] {
        network::CodeWraps::Made made;
        try {
            made = network::CodeWraps::makeAll(*codes, *held);
        } catch (const std::exception& e) {
            qWarning() << "DM: could not wrap the code key:" << e.what();
        }
        held->wipe();
        for (QString& code : *codes) wipeString(code);
        return made;
    }));
}

// --- Recovery ---

void DmIdentityController::onBackupCodeRecoverySubmitted(const QString& accountId) {
    pendingRecovery_          = PendingRecovery::BackupCode;
    pendingRecoveryAccountId_ = accountId;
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
        // Nothing still waiting to be written may bring a history file back.
        VaultRotation::stop();
        network::DmHistoryStore::closeAll();
        const int removed = LocalVault::purge(accountId);
        qInfo() << "DM: seed-phrase recovery - purged" << removed
                << "local file(s). A new identity will be generated at next login.";
        forgetPendingRecovery();
        return;
    }

    // A backup code: the vault here stays as it is. The new password does not open it, so the next
    // sign-in starts a new one, and the code's wrap of the code key brings the account back
    // (CodeRecoveryController), whichever device this is.
    forgetPendingRecovery();
}

void DmIdentityController::onRecoveryFailed() {
    forgetPendingRecovery();
}

void DmIdentityController::forgetPendingRecovery() {
    pendingRecovery_ = PendingRecovery::None;
    pendingRecoveryAccountId_.clear();
}

void DmIdentityController::ensureDmIdentity(const QString& accountId, QString storageSecret, QByteArray deviceKey) {
    // Whatever way this ends, nothing it was handed outlives it here; the
    // worker has copies of its own, which it wipes.
    const auto forgetSecrets = qScopeGuard([&storageSecret, &deviceKey] {
        wipeString(storageSecret);
        wipeBytes(deviceKey);
    });

    // A session that is retried still holds the identity it opened, and
    // handles what arrives with it, whether or not it is opened again.
    if (!accountId.isEmpty() && session_->dmAccountId() == accountId && !session_->dmMasterKey().isEmpty()) {
        socketManager_->setDmIdentityOpen(true);

        // A new connection names its device again.
        sendHello();
    }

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

    // Opened on a worker. What the server sends meanwhile waits, in order,
    // as it did while this ran here: a DM handled before the identity is up
    // would be lost.
    const quint64 request = ++openRequest_;
    openPending_ = request;
    socketManager_->holdFrames(true);

    // Not held for ever: frames pile up meanwhile, and past the queue's
    // limit the connection would end in a loop of retries. An opening that
    // takes this long ends the login, said plainly; its result is dropped.
    QTimer::singleShot(kMaxOpenMs, this, [this, request] {
        if (openPending_ != request || request != openRequest_) return;
        qWarning() << "DM: the vault took too long to open; ending the login.";
        // Still held: the sign-out that follows drops them with the
        // connection, rather than DMs being handled with no identity.
        openPending_ = 0;
        ++openRequest_;
        emit identityFailed(QStringLiteral("VAULT_TIMEOUT"));
    });

    auto secret = std::make_shared<QString>(storageSecret.constData(), storageSecret.size());
    auto device = std::make_shared<QByteArray>(deviceKey.constData(), deviceKey.size());

    auto* watcher = new QFutureWatcher<OpenedVault>(this);
    connect(watcher, &QFutureWatcher<OpenedVault>::finished, this, [this, watcher, request, accountId] {
        OpenedVault opened = watcher->future().takeResult();
        watcher->deleteLater();

        const auto wipeOpened = qScopeGuard([&opened] {
            wipeBytes(opened.masterKey);
            wipeKeys(opened.oldKeys);
            wipeBytes(opened.identity.dhPrivateKey);
            wipeBytes(opened.identity.signPrivateKey);
            opened.device.wipeSecret();
        });

        // A logout, or another login, since: not this session's to install,
        // and the hold, if any, is the newer one's. The keys it held go,
        // unless the session that is up opened the same vault.
        if (request != openRequest_) {
            // Not while a newer opening runs: it may hold these very keys.
            if (openPending_ == 0 && session_->dmMasterKey() != opened.masterKey) {
                QList<QByteArray> held = opened.oldKeys;
                held.prepend(opened.masterKey);
                LocalVault::dropKeys(held);
                wipeKeys(held);
            }
            return;
        }
        openPending_ = 0;
        const auto release = qScopeGuard([this] { socketManager_->holdFrames(false); });

        if (opened.deviceRejected) {
            qWarning() << "DM: the remembered login's key does not open the vault for account" << accountId;
            emit identityFailed(QStringLiteral("DEVICE_KEY_REJECTED"));
            return;
        }
        if (!opened.error.isEmpty()) {
            qWarning() << "DM identity setup failed:" << opened.error;
            emit identityFailed(opened.error);
            return;
        }

        // A new device in place of one from before device keys: the lists it was on named its old id,
        // so none of them is this device's, and the server's first answer is taken as for a new device.
        if (opened.deviceRenewed)
            network::DeviceList::forget(accountId, QString::number(session_->user().userId()), opened.masterKey);

        session_->setDmDeviceId(opened.device.deviceId);
        installIdentity(accountId, opened.masterKey, opened.identity, opened.firstTime, opened.reset, opened.discarded,
                        opened.erased, opened.oldKeys);
    });

    // An account its Apoptosis Code erased signs in with two secrets, and
    // this device's vault is under whichever was typed last: one that does
    // not open now holds nothing worth keeping.
    const bool eraseUnreadable = socketManager_->accountErased();
    watcher->setFuture(QtConcurrent::run([accountId, serverTag, secret, device, eraseUnreadable] {
        OpenedVault opened = openVault(accountId, serverTag, *secret, *device, eraseUnreadable);
        wipeString(*secret);
        wipeBytes(*device);
        return opened;
    }));
}

void DmIdentityController::installIdentity(const QString& accountId, const QByteArray& masterKey,
                                           const DmIdentityService::Identity& identity, bool isFirstTimeIdentity,
                                           bool reset, int discarded, bool quiet, const QList<QByteArray>& oldKeys)
{
    try {
        if (reset && !quiet) {
            qWarning() << "DM: local key material for this account could not be unlocked and was"
                       << "set aside (" << discarded << "files). A new identity follows;"
                       << "peers will see a changed fingerprint.";
        }

        session_->setDmIdentity(accountId, masterKey, session::DmIdentity{
            identity.dhPublicKey,
            identity.dhPrivateKey,
            identity.signPublicKey,
            identity.signPrivateKey
        });

        // What arrives from here on is handled with it, and may be acknowledged.
        socketManager_->setDmIdentityOpen(true);

        // A rotation a kill or a sign-out cut short goes on where it was.
        if (!oldKeys.isEmpty()) VaultRotation::start(accountId, masterKey, oldKeys);

        // Said once everything is up: what this device had for the account
        // was set aside, and the people it talked to will see a new key.
        // Not after an erase by the Apoptosis Code: that sign-in must look like any other.
        if (reset && !quiet) emit identityReplaced(discarded);

        // The rest follows what the server says of this device: keys and the
        // first list, prekeys, or the link page. Held back while the password has to change.
        Q_UNUSED(isFirstTimeIdentity)
        sendHello();
    } catch (const std::exception& e) {
        qWarning() << "DM identity setup failed:" << e.what();
        emit identityFailed(QString::fromUtf8(e.what()));
    }
}

void DmIdentityController::ensurePrekeys(const QString& accountId, const QByteArray& masterKey, bool isFirstTimeIdentity) {
    try {
        // The signed prekey is bound to this server and this account.
        const QByteArray serverKey = socketManager_->currentServerIdentityKey();
        const QByteArray userId = QByteArray::number(session_->user().userId());
        const QByteArray deviceId = session_->dmDeviceId().toLatin1();
        const auto& identity = session_->dmIdentity();

        // Made anew, the keys the server had for this account are ones this device does not hold.
        const bool fresh = isFirstTimeIdentity || !PrekeyService::exists(accountId);
        if (fresh) {
            prekeyBundle_.currentSpk     = PrekeyService::generateSignedPrekey(identity.signPrivateKey, serverKey, userId, deviceId);
            prekeyBundle_.oneTimePrekeys = PrekeyService::generateOneTimePrekeys();
        } else {
            prekeyBundle_ = PrekeyService::load(accountId, masterKey);

            // Replaced when due, or when its signature does not bind this server, account and
            // device, as one signed before protocol 54 does not. The old one still answers requests
            // made against it during its grace period.
            const bool stale = !PrekeyService::signatureMatches(prekeyBundle_.currentSpk, identity.signPublicKey,
                                                                serverKey, userId, deviceId);
            if (stale || PrekeyService::needsRotation(prekeyBundle_.currentSpk)) {
                // Made first: if it cannot be, the prekeys stay as they were.
                PrekeyService::SignedPrekey next = PrekeyService::generateSignedPrekey(identity.signPrivateKey, serverKey, userId, deviceId);
                prekeyBundle_.previousSpk = prekeyBundle_.currentSpk;
                prekeyBundle_.currentSpk  = next;
            }
        }

        PrekeyService::store(accountId, masterKey, prekeyBundle_);
        if (!messageController_->passwordChangeRequired())
            socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, prekeyBundle_.oneTimePrekeys, fresh);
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
    // a crash would be answered again. One that cannot be written is not
    // answered at all; a full disk is no reason to end the app.
    try {
        PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
    } catch (const std::exception& e) {
        qWarning() << "DM: could not record the answered request:" << e.what();
        return false;
    }
    return true;
}

void DmIdentityController::republishPrekeys() {
    if (messageController_->passwordChangeRequired() || session_->dmAccountId().isEmpty()
        || prekeyBundle_.currentSpk.privateKey.isEmpty()) return;
    socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, prekeyBundle_.oneTimePrekeys, true);
}

void DmIdentityController::consumeOneTimePrekey(qint64 opkKeyId) {
    PrekeyService::consumeOneTimePrekey(prekeyBundle_, opkKeyId);
    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);
}

void DmIdentityController::onPasswordChangeCompleted() {
    if (session_->dmAccountId().isEmpty() || session_->dmIdentity().dhPublicKey.isEmpty()) return;

    // Held back until now; the device's state decides what is uploaded.
    sendHello();
}

// --- Linked devices ---

void DmIdentityController::sendHello() {
    if (helloSent_ || session_->dmAccountId().isEmpty() || session_->dmDeviceId().isEmpty()
        || messageController_->passwordChangeRequired() || !socketManager_->loggedIn_)
        return;

    // Signed with this device's own key over the connection's nonce: the id alone proves nothing.
    network::DeviceIdentity::Device device = network::DeviceIdentity::load(session_->dmAccountId(), session_->dmMasterKey());
    const auto wipeDevice = qScopeGuard([&device] { device.wipeSecret(); });
    if (!device.isValid() || device.deviceId != session_->dmDeviceId()) {
        qWarning() << "DM: this device's key does not open; not naming the device";
        return;
    }

    const QByteArray signature = device.signHello(socketManager_->currentServerIdentityKey(),
                                                  QString::number(session_->user().userId()),
                                                  socketManager_->deviceNonce());
    if (signature.isEmpty()) {
        qWarning() << "DM: no device nonce on this connection; not naming the device";
        return;
    }

    helloSent_ = socketManager_->sendDeviceHello(device.deviceId, device.signPublicKey, signature);
}

void DmIdentityController::sendHelloAgain() {
    // Allowed again only while first or unlinked, with the same id.
    if (deviceState_ == DeviceState::Linked) return;
    helloSent_ = false;
    sendHello();
}

void DmIdentityController::onDeviceFrame(quint32 magic, const QJsonObject& obj) {
    if (session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty()) return;

    if (magic == MAGIC_DEVICE_LIST_FETCH_RESPONSE) {
        // The own list asked for, or a refusal that names no account (it came before the request
        // was read): either way the answer to the check, a refusal being a list that could not be had.
        const QString named = obj.value("userId").toString();
        const bool refused = obj.value("status").toString() != QLatin1String("success");
        if (checkingRemoval_ && (named == QString::number(session_->user().userId()) || (refused && named.isEmpty())))
            onOwnListForRemoval(obj);
        return;
    }

    if (magic == MAGIC_DEVICE_LIST_PUBLISH_RESPONSE) {
        if (!publishingFirst_) return;
        const network::DeviceList published = *publishingFirst_;
        publishingFirst_.reset();

        if (obj.value("status").toString() != QLatin1String("success")) {
            const QString error = obj.value("error").toString();
            qWarning() << "DM: the first device list was refused:" << error;

            // Another device published meanwhile: asked again, this one is unlinked now.
            if (error == QLatin1String("STALE_VERSION")) sendHelloAgain();
            return;
        }

        // Linked from here on: the mailbox drains and the prekey count comes.
        network::DeviceList::remember(session_->dmAccountId(), QString::number(session_->user().userId()),
                                      session_->dmMasterKey(), published);
        linkedVersion_ = published.version;
        const bool afterStartOver = std::exchange(startingOver_, false);
        deviceState_ = DeviceState::Linked;
        session_->setDmDeviceLinked(true);
        emit deviceStateChanged(deviceState_);
        announceReady();
        if (afterStartOver) emit startedOver();

        // No list before this one, so the server holds no wraps (no linked HELLO says so this session):
        // codes from before show the Recovery line, unless they are the registration's, wrapped just below.
        if (pendingBackupCodes_.isEmpty()) emit codeWrapsReported(false);

        // The codes made at registration wait for this device's code key, made just now.
        applyPendingBackupCodeWraps();
        return;
    }

    if (magic != MAGIC_DEVICE_HELLO_RESPONSE) return;

    if (obj.value("status").toString() != QLatin1String("success")) {
        const QString error = obj.value("error").toString();
        qWarning() << "DM: DEVICE_HELLO refused:" << error;

        // The list kept changing while the server bound this connection: asked once more, a moment later.
        if (error == QLatin1String("SERVER_BUSY") && !busyRetried_) {
            busyRetried_ = true;
            QPointer<DmIdentityController> self(this);
            QTimer::singleShot(kBusyRetryMs, this, [self] {
                if (!self || self->deviceState_ == DeviceState::Linked) return;
                self->helloSent_ = false;
                self->sendHello();
            });
        }

        // INVALID_FORMAT, BAD_SIGNATURE: this connection stays unnamed; the next one names it afresh.
        return;
    }

    maxDevices_ = std::clamp(obj.value("maxDevices").toInt(network::DeviceList::kMaxDevices), 1, network::DeviceList::kMaxDevices);

    const QString state = obj.value("state").toString();
    if (state == QLatin1String("linked")) becomeLinked(obj);
    else if (state == QLatin1String("first")) becomeFirst();
    else if (state == QLatin1String("unlinked")) becomeUnlinked();
    else qWarning() << "DM: DEVICE_HELLO answered an unknown state" << state;
}

void DmIdentityController::becomeFirst() {
    const QString accountId = session_->dmAccountId();
    const QString userId = QString::number(session_->user().userId());

    deviceState_ = DeviceState::First;
    session_->setDmDeviceLinked(false);
    emit deviceStateChanged(deviceState_);

    // An account this device has seen a list of, now with none: the server lost it, or was made to.
    // A first list from here would make this device the only one; not without the user (Start over).
    const auto held = network::DeviceList::cached(accountId, userId, session_->dmMasterKey());
    if (held && held->version >= 1 && !startingOver_) {
        qWarning() << "DM: the server holds no device list for an account this device saw one for; not publishing";
        if (!blockedFirst_) {
            blockedFirst_ = true;
            emit deviceListLost();
        }
        return;
    }
    const auto& identity = session_->dmIdentity();

    // The keys, the prekeys, then the list: the server takes them in that order,
    // and the list, once taken, makes this device linked.
    socketManager_->uploadDmIdentityKeys(QString::fromLatin1(identity.dhPublicKey.toHex()), identity.signPublicKey);

    const network::AccountKeys::Keys keys = network::AccountKeys::create(accountId, session_->dmMasterKey());
    if (!keys.isValid()) qWarning() << "DM: the account keys could not be made";

    ensurePrekeys(accountId, session_->dmMasterKey(), !PrekeyService::exists(accountId));

    network::DeviceList list;
    list.version = 1;
    list.ids = { session_->dmDeviceId() };
    if (!list.sign(identity.signPrivateKey, socketManager_->currentServerIdentityKey(), userId)) {
        qWarning() << "DM: the first device list could not be signed";
        return;
    }
    publishingFirst_ = list;
    socketManager_->sendDeviceListPublish(list.toJson());
}

void DmIdentityController::becomeLinked(const QJsonObject& hello) {
    const QString accountId = session_->dmAccountId();
    const QString userId = QString::number(session_->user().userId());

    QJsonObject listJson{ {"version", hello.value("listVersion")}, {"devices", hello.value("devices")},
                          {"signature", hello.value("signature")} };
    std::optional<network::DeviceList> list = network::DeviceList::fromJson(listJson);

    // Only a list proven in the key log counts (17b-2); without the proof it is as if none came.
    if (list && !dmwire::helloListLogged(hello, userId, *list, socketManager_->currentServerIdentityKey())) {
        qWarning() << "DM: the server's list of this account's devices is not proven in its key log; not taken";
        list.reset();
    }

    // Linked just after a link brought another identity: that one is this device's now, if the
    // list the server holds is signed by it. One that does not sign it is not taken.
    if (list && DmIdentityService::exists(accountId)) {
        try {
            const DmIdentityService::Identity onDisk = DmIdentityService::load(accountId, session_->dmMasterKey());
            if (onDisk.signPublicKey != session_->dmIdentity().signPublicKey) {
                if (list->verify(onDisk.signPublicKey, socketManager_->currentServerIdentityKey(), userId))
                    reloadIdentityIfReplaced();
                else
                    qWarning() << "DM: the identity on disk did not sign the account's device list; not taken";
            }
        } catch (const std::exception& e) {
            qWarning() << "DM: the identity on disk does not open:" << e.what();
        }
    }

    // The list the server holds, signed by this account's identity key, or
    // not believed: kept as the last one seen, and the sessions of devices
    // no longer on it go.
    if (list && list->verify(session_->dmIdentity().signPublicKey, socketManager_->currentServerIdentityKey(), userId)) {
        const auto update = network::DeviceList::remember(accountId, userId, session_->dmMasterKey(), *list);
        if (!update.accepted()) {
            qWarning() << "DM: the server handed out an older list of this account's devices; ignored";
        } else {
            for (const QString& device : network::DmSessionStore::devices(accountId, userId))
                if (!list->contains(device)) network::DmSessionStore::remove(accountId, userId, device);
            if (list->contains(session_->dmDeviceId())) linkedVersion_ = list->version;
        }
    } else {
        qWarning() << "DM: the server's list of this account's devices is not signed by its identity key";
    }

    deviceState_ = DeviceState::Linked;
    session_->setDmDeviceLinked(true);
    emit deviceStateChanged(deviceState_);

    // Whether the account's codes wrap its code key on the server (17d-3); said only by a server that knows.
    if (hello.contains("codeWraps")) emit codeWrapsReported(hello.value("codeWraps").toBool());

    // This device's own prekeys, under its own id.
    if (!readyEmitted_ || prekeyBundle_.currentSpk.privateKey.isEmpty())
        ensurePrekeys(accountId, session_->dmMasterKey(), false);
    announceReady();
    applyPendingBackupCodeWraps();
}

void DmIdentityController::announceReady() {
    if (readyEmitted_) return;
    readyEmitted_ = true;

    emit identityReady();
}

void DmIdentityController::becomeUnlinked() {
    const QString accountId = session_->dmAccountId();
    const QString userId = QString::number(session_->user().userId());

    deviceState_ = DeviceState::Unlinked;
    session_->setDmDeviceLinked(false);
    emit deviceStateChanged(deviceState_);

    // On no list here ever: a device new to the account, to be linked.
    const auto held = network::DeviceList::cached(accountId, userId, session_->dmMasterKey());
    const std::optional<quint32> since = devremoval::versionWithSelf(held, session_->dmDeviceId());
    if (!since) {
        emit deviceUnlinked(false);
        return;
    }

    // On the list once: the account's own key decides, from the list as the server holds it now.
    removalSince_ = *since;
    checkingRemoval_ = true;
    socketManager_->requestDeviceList(userId);
}

void DmIdentityController::onOwnListForRemoval(const QJsonObject& answer) {
    checkingRemoval_ = false;
    const QString accountId = session_->dmAccountId();
    const QString userId = QString::number(session_->user().userId());
    const QByteArray serverKey = socketManager_->currentServerIdentityKey();

    // Fetched, signed by the server as its answer, and by the identity key this device holds; or nothing.
    std::optional<network::DeviceList> fresh;
    bool verifies = false;
    if (answer.value("status").toString() == QLatin1String("success")) {
        if (const auto parsed = dmwire::parseListAnswer(answer); parsed && dmwire::listAnswerSigned(*parsed, serverKey)) {
            fresh = parsed->list;
            verifies = fresh->verify(session_->dmIdentity().signPublicKey, serverKey, userId);
        }
    }

    switch (devremoval::decide(session_->dmDeviceId(), removalSince_, fresh, verifies)) {
        case devremoval::Verdict::NotRemoved:
            // Back on the list meanwhile (linked again): named once more, which now answers linked.
            network::DeviceList::remember(accountId, userId, session_->dmMasterKey(), *fresh);
            if (!helloAgainForList_) {
                helloAgainForList_ = true;
                sendHelloAgain();
            }
            return;

        case devremoval::Verdict::Erase:
            giveUpAccountMaterial(true);
            emit deviceUnlinked(true);
            return;

        case devremoval::Verdict::Quarantine:
            giveUpAccountMaterial(false);
            emit deviceUnlinked(true);
            return;

        case devremoval::Verdict::NewDevice:
            emit deviceUnlinked(false);
            return;
    }
}

void DmIdentityController::onRemovedWhileConnected(const QJsonObject& listJson) {
    const QString accountId = session_->dmAccountId();
    const QString userId = QString::number(session_->user().userId());
    if (accountId.isEmpty() || session_->dmMasterKey().isEmpty() || session_->dmDeviceId().isEmpty()) return;

    const QByteArray signKey = session_->dmIdentity().signPublicKey;
    const QByteArray serverKey = socketManager_->currentServerIdentityKey();

    // No list can be fetched now. The server hands on the list that left this device out; it counts
    // only when the account's key signed it and a proof shows it in the key log (17b-2). Without one it
    // is only a hint: the newest list held is all there is, and the next sign-in fetches the list with
    // its proof (becomeUnlinked()).
    const auto held = network::DeviceList::cached(accountId, userId, session_->dmMasterKey());
    const std::optional<quint32> since = linkedVersion_ ? linkedVersion_
                                                        : devremoval::versionWithSelf(held, session_->dmDeviceId());

    // Erased only if the list is newer than the one this device was linked on and leaves it out;
    // otherwise moved aside. Never on a list here (a device waiting to be linked when the account
    // started over): nothing to give up.
    if (!since) return;

    std::optional<network::DeviceList> newest = held;
    if (const auto handed = network::DeviceList::fromJson(listJson);
        handed && handed->verify(signKey, serverKey, userId)
        && network::keylog::verifyDeviceList(listJson.value("log"), userId, *handed, serverKey)
        && (!held || handed->version >= held->version))
        newest = handed;

    const bool verifies = newest && newest->verify(signKey, serverKey, userId);
    const devremoval::Verdict verdict = devremoval::decide(session_->dmDeviceId(), since, newest, verifies);

    // Only what the account's key settles is acted on here. Anything less waits for the next
    // HELLO, whose answer decides with the list as the server holds it then (becomeUnlinked()).
    if (verdict != devremoval::Verdict::Erase) {
        qWarning() << "DM: the server says this device was removed; left to the next sign-in to settle";
        return;
    }
    giveUpAccountMaterial(true);
}

void DmIdentityController::giveUpAccountMaterial(bool erase) {
    const QString accountId = session_->dmAccountId();

    // Nothing still waiting to be written may bring a file back. The vault and this device's own
    // file stay: it is linked again with them.
    VaultRotation::stop();
    network::DmHistoryStore::closeAll();
    network::DmSessionStore::closeAll();
    clearLocalPrekeys();

    if (erase) {
        qWarning() << "DM: this device was removed from the account by another device; erasing what it held";
        qInfo() << "DM: erased" << LocalVault::eraseKeepingVault(accountId) << "file(s) of the removed device";
    } else {
        qWarning() << "DM: the server says this device was removed, which its own lists do not confirm;"
                   << "moving what it held aside";
        qInfo() << "DM: moved" << LocalVault::quarantine(accountId) << "file(s) into quarantine";
    }
    linkedVersion_.reset();
}

bool DmIdentityController::startOver() {
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    const bool blocked = deviceState_ == DeviceState::First && blockedFirst_;
    if ((deviceState_ != DeviceState::Unlinked && !blocked) || accountId.isEmpty() || masterKey.isEmpty()) return false;

    // The account's material here goes first, but for the vault and this device's id.
    network::DmHistoryStore::closeAll();
    network::DmSessionStore::closeAll();
    clearLocalPrekeys();
    const QString keep = QStringLiteral("dm_device_%1.json").arg(accountId);
    for (const QString& path : LocalVault::sealedFilesFor(accountId)) {
        const QString name = QFileInfo(path).fileName();
        if (name == keep || !path.contains(accountId)) continue;
        QFile::remove(path);
    }

    try {
        const DmIdentityService::Identity identity = DmIdentityService::generateAndStore(accountId, masterKey);
        session_->setDmIdentity(accountId, masterKey, session::DmIdentity{
            identity.dhPublicKey, identity.dhPrivateKey, identity.signPublicKey, identity.signPrivateKey });
    } catch (const std::exception& e) {
        qWarning() << "DM: Start over could not make a new identity:" << e.what();
        return false;
    }
    network::AccountKeys::create(accountId, masterKey);
    startingOver_ = true;
    blockedFirst_ = false;

    // The server drops the codes' wraps with the old keys: new codes carry the new ones.
    emit codeWrapsReported(false);

    // The server drops the old list and devices, and answers as for a first device.
    socketManager_->uploadDmIdentityKeys(QString::fromLatin1(session_->dmIdentity().dhPublicKey.toHex()),
                                         session_->dmIdentity().signPublicKey, true);
    return true;
}

bool DmIdentityController::reloadIdentityIfReplaced() {
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty() || !DmIdentityService::exists(accountId)) return false;

    try {
        const DmIdentityService::Identity identity = DmIdentityService::load(accountId, masterKey);
        if (identity.signPublicKey == session_->dmIdentity().signPublicKey) return false;

        session_->setDmIdentity(accountId, masterKey, session::DmIdentity{
            identity.dhPublicKey, identity.dhPrivateKey, identity.signPublicKey, identity.signPrivateKey });
    } catch (const std::exception& e) {
        qWarning() << "DM: the identity on disk does not open:" << e.what();
        return false;
    }

    // Prekeys made for the identity this device had before are of no use under the new one.
    clearLocalPrekeys();
    QFile::remove(QDir(LocalVault::dataDir()).filePath(QStringLiteral("dm_prekeys_%1.json").arg(accountId)));
    return true;
}

bool DmIdentityController::adoptRecoveredIdentity() {
    if (deviceState_ == DeviceState::Linked) return false;
    return reloadIdentityIfReplaced();
}

bool DmIdentityController::reloadAfterLink() {
    if (!transferredIdentityValid()) return false;
    reloadIdentityIfReplaced();

    sendHelloAgain();
    return true;
}

bool DmIdentityController::transferredIdentityValid() {
    const QString accountId = session_->dmAccountId();
    const QByteArray masterKey = session_->dmMasterKey();
    if (accountId.isEmpty() || masterKey.isEmpty()) return false;

    // Not taken: what the link brought goes, so nothing later picks it up (becomeLinked() would
    // otherwise find it on disk). The device stays unlinked, and is linked afresh with new words.
    const auto refuse = [&] {
        DmIdentityService::remove(accountId);
        network::AccountKeys::remove(accountId);
        return false;
    };

    try {
        // Read before it is taken: the identity a link brought has to be the one that signed the
        // account's list it brought along.
        const DmIdentityService::Identity identity = DmIdentityService::load(accountId, masterKey);
        const QString userId = QString::number(session_->user().userId());
        const auto own = network::DeviceList::cached(accountId, userId, masterKey);
        if (!own || !own->verify(identity.signPublicKey, socketManager_->currentServerIdentityKey(), userId)) {
            qWarning() << "DM: the identity a link brought did not sign the account's device list; removed";
            return refuse();
        }
    } catch (const std::exception& e) {
        qWarning() << "DM: the identity a link brought does not open:" << e.what() << "- removed";
        return refuse();
    }
    return true;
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

    if (messageController_->passwordChangeRequired()
        || session_->dmAccountId().isEmpty()
        || session_->dmMasterKey().isEmpty()) {
        return;
    }

    // More on file than this device holds: keys it let go, or made on
    // another install, which it could never answer. A request is only ever
    // made with one the server still has, so fewer is normal; more is not.
    if (count > prekeyBundle_.oneTimePrekeys.size()) {
        qInfo() << "The server holds" << count << "one-time prekeys, this device" << prekeyBundle_.oneTimePrekeys.size()
                << "- publishing them in place of the others";
        republishPrekeys();
        return;
    }

    // A count from the server: below zero it would ask for more keys than a batch holds.
    count = std::clamp(count, 0, PrekeyService::kOpkBatchSize);
    if (count >= kReplenishThreshold) return;

    // The same low count again, or one counted before the last upload landed:
    // what that upload brought is all it needs.
    if (lastReplenish_.isValid() && lastReplenish_.elapsed() < kReplenishQuietMs) return;
    lastReplenish_.start();

    auto fresh = PrekeyService::generateOneTimePrekeys(PrekeyService::kOpkBatchSize - count);
    prekeyBundle_.oneTimePrekeys += fresh;

    // Newest last: whatever is over the cap is the oldest, the keys most
    // likely taken long ago by a peer who never wrote.
    auto& kept = prekeyBundle_.oneTimePrekeys;
    const qsizetype drop = std::max<qsizetype>(0, kept.size() - kMaxLocalOneTimePrekeys);
    if (drop > 0) {
        for (qsizetype i = 0; i < drop; ++i)
            if (!kept[i].privateKey.isEmpty())
                sodium_memzero(kept[i].privateKey.data(), static_cast<size_t>(kept[i].privateKey.size()));
        kept.remove(0, drop);
    }

    PrekeyService::store(session_->dmAccountId(), session_->dmMasterKey(), prekeyBundle_);

    // Keys let go here go from the server too, or it would hand them out first, being the oldest.
    if (drop > 0) socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, kept, true);
    else socketManager_->uploadPrekeys(prekeyBundle_.currentSpk, fresh);
}

} // namespace synapsys::controller
