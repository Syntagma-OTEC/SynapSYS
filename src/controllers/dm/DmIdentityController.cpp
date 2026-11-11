#include "DmIdentityController.h"

#include <QDebug>
#include <QFutureWatcher>
#include <QMutex>
#include <QMutexLocker>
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

            out.firstTime = !DmIdentityService::exists(accountId);
            out.identity = out.firstTime ? DmIdentityService::generateAndStore(accountId, out.masterKey)
                                         : DmIdentityService::load(accountId, out.masterKey);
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

void DmIdentityController::resetPending() {
    // Whatever is still being opened belongs to the session that ended.
    ++openRequest_;
    ++replaceRequest_;
    replacing_ = false;
    forgetPendingPasswordChange();
    forgetPendingRecovery();
}

// --- Password changes ---

void DmIdentityController::onPasswordChangeSubmitted(const QString& oldSecret, const QString& newSecret,
                                                     const QString& newCredential)
{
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
    pendingCredential_ = newCredential;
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
            applyPendingBackupCodeWraps();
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

void DmIdentityController::replaceLocalKeys(const QString& storageSecret, const QString& credential) {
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
    connect(watcher, &QFutureWatcher<Made>::finished, this, [this, watcher, request, accountId, credential] {
        Made made = watcher->future().takeResult();
        watcher->deleteLater();
        const auto wipeMade = qScopeGuard([&made] { wipeBytes(made.rotation.newKey); });

        // A logout since: the vault holds the new key, and the next login opens it.
        if (request != replaceRequest_ || session_->dmAccountId() != accountId) return;
        replacing_ = false;

        if (!made.error.isEmpty()) {
            emit localKeysReplaced(false, made.error);
            applyPendingBackupCodeWraps();
            return;
        }

        switchToKey(accountId, made.rotation.newKey);

        // The codes wrapped the old key, and went with it.
        if (!credential.isEmpty()) socketManager_->sendBackupCodeRegenerate(credential);
        emit localKeysReplaced(true, QString());
        applyPendingBackupCodeWraps();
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

    if (keep && settled) {
        switchToKey(accountId, pendingNewKey_);

        // The codes wrapped the old key, and went with it.
        if (!pendingCredential_.isEmpty()) socketManager_->sendBackupCodeRegenerate(pendingCredential_);
    }

    forgetPendingPasswordChange();
    applyPendingBackupCodeWraps();
}

void DmIdentityController::forgetPendingPasswordChange() {
    ++passwordRequest_;
    passwordChangePending_ = false;
    passwordAnswer_ = PasswordAnswer::None;
    pendingWrapId_.clear();
    wipeBytes(pendingNewKey_);
    wipeString(pendingCredential_);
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

    // Nor while the key is being replaced: the codes wrap the key that stays,
    // so they wait for the change to settle.
    if (passwordChangePending_ || replacing_) return;

    // On a worker: a derivation per code, eight of them, is seconds on a slow machine.
    const QString accountId = session_->dmAccountId();
    auto key = std::make_shared<QByteArray>(session_->dmMasterKey().constData(), session_->dmMasterKey().size());
    auto codes = std::make_shared<QStringList>();
    for (const QString& code : pendingBackupCodes_) codes->append(QString(code.constData(), code.size()));

    pendingCodesAccountId_.clear();
    for (QString& code : pendingBackupCodes_) wipeString(code);
    pendingBackupCodes_.clear();

    vaultWork_ = QtConcurrent::run([accountId, key, codes] {
        try {
            LocalVault::setBackupCodeWraps(accountId, *key, *codes);
        } catch (const std::exception& e) {
            // Not fatal: the account works, it just cannot keep its DM history
            // through a backup-code recovery.
            qWarning() << "DM: could not write backup-code wraps:" << e.what()
                       << "- backup-code recovery will not preserve local DM material.";
        }
        wipeBytes(*key);
        for (QString& code : *codes) wipeString(code);
    });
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
        // Nothing still waiting to be written may bring a history file back.
        VaultRotation::stop();
        network::DmHistoryStore::closeAll();
        const int removed = LocalVault::purge(accountId);
        qInfo() << "DM: seed-phrase recovery - purged" << removed
                << "local file(s). A new identity will be generated at next login.";
        forgetPendingRecovery();
        return;
    }

    // On a worker (Argon2id per wrap tried); a login meanwhile waits for it
    // at the vault's lock, and so opens what it leaves.
    auto code = std::make_shared<QString>(pendingRecoveryCode_.constData(), pendingRecoveryCode_.size());
    auto secret = std::make_shared<QString>(pendingRecoveryNewSecret_.constData(), pendingRecoveryNewSecret_.size());
    forgetPendingRecovery();

    vaultWork_ = QtConcurrent::run([accountId, code, secret] {
        try {
            LocalVault::recoverWithBackupCode(accountId, *code, *secret);
            qInfo() << "DM: backup-code recovery - a new local key under the new password; files are sealed again at the next sign-in.";
        } catch (const std::exception& e) {
            // Expected on a device that never held this account's vault. The next login
            // resets and regenerates.
            qWarning() << "DM: backup-code recovery could not reopen the local vault:" << e.what()
                       << "- local DM material will be discarded at next login.";
        }
        wipeString(*code);
        wipeString(*secret);
    });
}

void DmIdentityController::onRecoveryFailed() {
    forgetPendingRecovery();
}

void DmIdentityController::forgetPendingRecovery() {
    pendingRecovery_ = PendingRecovery::None;
    pendingRecoveryAccountId_.clear();
    wipeString(pendingRecoveryCode_);
    wipeString(pendingRecoveryNewSecret_);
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
    if (!accountId.isEmpty() && session_->dmAccountId() == accountId && !session_->dmMasterKey().isEmpty())
        socketManager_->setDmIdentityOpen(true);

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

        // Held back while the password has to change; see onPasswordChangeCompleted().
        if (!messageController_->passwordChangeRequired())
            socketManager_->uploadDmIdentityKeys(
                QString::fromLatin1(session_->dmIdentity().dhPublicKey.toHex()),
                session_->dmIdentity().signPublicKey
            );

        ensurePrekeys(accountId, session_->dmMasterKey(), isFirstTimeIdentity);
        applyPendingBackupCodeWraps();

        emit identityReady();

        // A password change taken by a sign-in rather than its answer dropped
        // the codes' wraps, and nobody asked for new ones yet.
        if (LocalVault::backupCodesStale(accountId)) emit backupCodesStale();

        // A rotation a kill or a sign-out cut short goes on where it was.
        if (!oldKeys.isEmpty()) VaultRotation::start(accountId, masterKey, oldKeys);

        // Said once everything is up: what this device had for the account
        // was set aside, and the people it talked to will see a new key.
        // Not after an erase by the Apoptosis Code: that sign-in must look like any other.
        if (reset && !quiet) emit identityReplaced(discarded);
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
        const auto& identity = session_->dmIdentity();

        // Made anew, the keys the server had for this account are ones this device does not hold.
        const bool fresh = isFirstTimeIdentity || !PrekeyService::exists(accountId);
        if (fresh) {
            prekeyBundle_.currentSpk     = PrekeyService::generateSignedPrekey(identity.signPrivateKey, serverKey, userId);
            prekeyBundle_.oneTimePrekeys = PrekeyService::generateOneTimePrekeys();
        } else {
            prekeyBundle_ = PrekeyService::load(accountId, masterKey);

            // Replaced when due, or when its signature does not bind this server and account,
            // as one signed before protocol 52 does not. The old one still answers requests
            // made against it during its grace period.
            const bool stale = !PrekeyService::signatureMatches(prekeyBundle_.currentSpk, identity.signPublicKey,
                                                                serverKey, userId);
            if (stale || PrekeyService::needsRotation(prekeyBundle_.currentSpk)) {
                // Made first: if it cannot be, the prekeys stay as they were.
                PrekeyService::SignedPrekey next = PrekeyService::generateSignedPrekey(identity.signPrivateKey, serverKey, userId);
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
