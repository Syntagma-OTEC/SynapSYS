#include "AuthController.h"
#include "src/crypto/SecretWipe.h"

#include "src/session/ClientSession.h"
#include "src/crypto/PasswordPolicy.h"
#include "src/network/SocketManager.h"
#include "src/store/ServerManager.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/servers/ServerListController.h"
#include "src/ui/pages/login/LoginPage.h"
#include "src/ui/pages/login/RecoveryForm.h"
#include "src/ui/pages/login/RegisterForm.h"
#include "src/ui/base/widgets/BusyOverlay.h"
#include "src/crypto/AuthUtils.h"
#include "src/shared/LoginCredential.h"
#include "src/model/User.h"
#include "ui_loginPage.h"

#include "src/platform/CredentialStore.h"
#include "src/vault/LocalVault.h"
#include "src/prefs/AppLockSettings.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QCoreApplication>
#include <QFutureWatcher>
#include <QThreadPool>
#include <QtConcurrent/QtConcurrentRun>

#include <sodium.h>

using synapsys::model::User;

namespace {
    /** @brief Where a server's remembered login is kept, under "/<server id>"; alone, the one a device kept before each server had its own. */
    constexpr auto kRememberedLoginKey = "remembered-login";
    constexpr auto kRememberedLoginLabel = "SynapSYS remembered login";

    /**
     * @brief What a remembered login holds: a resume token, and the device
     *        key that opens the vault's device wrap.
     *
     * Nothing derived from the password. Versions 2 and 3 held the storage
     * secret, and 2 the login credential too; they are read only to be
     * forgotten. The device key is empty while the app lock is on.
     */
    constexpr int kRememberedLoginVersion = 4;

    /** @return Whether a saved server's id may name a keyring entry and a settings group: the server list is a file anyone could edit. */
    bool idShaped(const QString& id) {
        if (id.isEmpty() || id.size() > 64) return false;
        for (const QChar c : id)
            if (!(c.unicode() < 128 && c.isLetterOrNumber()) && c != u'-') return false;
        return true;
    }

    QString storeKeyFor(const QString& serverId) {
        return QLatin1String(kRememberedLoginKey) + QLatin1Char('/') + serverId;
    }

    /** @brief The settings group of a server's remembered login: the account's name, and whether it asks for the password. */
    QString groupFor(const QString& serverId) {
        return QStringLiteral("auth/remembered/") + serverId;
    }

    /**
     * @brief Where the credential store is worked off the UI thread.
     *
     * One thread, so what is queued runs in the order it was: a token
     * refresh and the removal that follows a sign-out cannot swap. Whoever
     * reads or removes waits for it first (see loadRememberedLogin()).
     */
    QThreadPool& credentialPool() {
        static QThreadPool pool;
        static const bool once = [] { pool.setMaxThreadCount(1); return true; }();
        Q_UNUSED(once);
        return pool;
    }

    QByteArray packRememberedLogin(const QString& resumeToken, const QByteArray& deviceKey, const QString& accountId) {
        QJsonObject o;
        o["v"]           = kRememberedLoginVersion;
        o["resumeToken"] = resumeToken;
        o["deviceKey"]   = QString::fromLatin1(deviceKey.toBase64());
        o["accountId"]   = accountId;
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }
}

namespace synapsys::controller {

AuthController::AuthController(
    LoginPage*              page,
    MessageController*      messageController,
    network::SocketManager* socketManager,
    session::ClientSession* session,
    ServerListController*   serverListController,
    ui::IUserPrompts*       prompts,
    QMainWindow*            mainWindow,
    QObject*                parent
)
    : QObject(parent),
      page_(page),
      ui_(page->form()),
      messageController_(messageController),
      socketManager_(socketManager),
      session_(session),
      serverListController_(serverListController),
      prompts_(prompts),
      mainWindow_(mainWindow)
{
    Q_ASSERT(ui_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);
    Q_ASSERT(serverListController_);
    Q_ASSERT(prompts_);
    Q_ASSERT(mainWindow_);
}

void AuthController::connectSignals() {
    connect(ui_->btnRecover, &QPushButton::clicked,
            this, &AuthController::openRecovery);

    connect(page_->registerForm(), &RegisterForm::submitted, this, &AuthController::handleRegister);

    // A registration waits from the moment it is confirmed until the new
    // account's details are up; a login from the moment it is asked for until
    // the chat page has its own wait up, for the channels and members. Either
    // ends early if it fails, whichever way.
    connect(socketManager_, &network::SocketManager::registrationComplete, this, [this] {
        QMetaObject::invokeMethod(this, &AuthController::stopWaiting, Qt::QueuedConnection);
    });
    connect(messageController_, &MessageController::loginSuccessful, this, [this] {
        QMetaObject::invokeMethod(this, &AuthController::stopWaiting, Qt::QueuedConnection);
    });
    connect(messageController_, &MessageController::registerFailed, this, &AuthController::stopWaiting);
    connect(messageController_, &MessageController::loginFailed, this, &AuthController::stopWaiting);
    connect(socketManager_, &network::SocketManager::serverUnreachable, this, &AuthController::stopWaiting);
    connect(socketManager_, &network::SocketManager::serverIdentityChanged, this, &AuthController::stopWaiting);
    connect(socketManager_, &network::SocketManager::connectionEnded, this, &AuthController::stopWaiting);

    // What a login was started with is for the answer on that connection. A
    // later login's answer (a retry, a remembered login) must not open a vault
    // with it: a wrong secret would set that vault aside.
    connect(socketManager_, &network::SocketManager::connectionEnded, this, &AuthController::clearPendingSecrets);

    // A server no longer saved keeps nothing to sign in with.
    connect(serverListController_, &ServerListController::serverRemoved, this, &AuthController::forgetServer);

    connect(page_->recoveryForm(), &RecoveryForm::backupCodeRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& code,
                     const QString& newPassword) {
            model::SavedServer server;
            if (!selectedServer(server)) return;

            const QString newSecret = storageSecretFor(newPassword);
            // Emitted before the request goes out, so the handler is holding the code by
            // the time the server answers.
            emit backupCodeRecoverySubmitted(accountId, code, newSecret);

            // The credential is derived once the server has proved which one it is.
            socketManager_->sendBackupCodeRecovery(server.id, server.host, server.port, accountId, code, newPassword);
        });

    connect(page_->recoveryForm(), &RecoveryForm::seedPhraseRecoveryRequested,
        this, [this](const QString& accountId,
                     const QStringList& phrase,
                     const QString& newPassword) {
            model::SavedServer server;
            if (!selectedServer(server)) return;

            emit seedPhraseRecoverySubmitted(accountId);
            socketManager_->sendSeedPhraseRecoveryRequest(server.id, server.host, server.port,
                                                          accountId, phrase, newPassword);
        });

    connect(messageController_, &MessageController::loginSuccessful,
        this, [this](const User& user) {
            // A login the user asked for has its server noted; a retry does not.
            QByteArray deviceKey;
            if (!pendingRememberServerId_.isEmpty()) deviceKey = confirmRememberedLogin(user.accountId());
            else refreshRememberedToken();

            // With the password, the vault opens under it and takes the
            // remembered login's device key; remembered, under that key alone.
            emit dmIdentityProvisioningNeeded(user.accountId(), pendingStorageSecret_, deviceKey);
            synapsys::crypto::wipeOwned(deviceKey);
            clearPendingSecrets();

            // Not for an account that is about to choose a new password anyway.
            if (pendingWeakPassword_ && !user.mustChangePassword()) emit weakPasswordInUse();
            pendingWeakPassword_ = false;
        });

    // Whatever ends the session on the server's word ends what it would have
    // come back with: the server ends the account's tokens along with it.
    connect(messageController_, &MessageController::forcedDisconnectReceived,
        this, [this](const QString& reasonCode) {
            static const QStringList ended = {
                QStringLiteral("KICKED_BY_ADMIN"), QStringLiteral("BANNED_BY_ADMIN"), QStringLiteral("ACCOUNT_DELETED"),
                QStringLiteral("PASSWORD_CHANGED"), QStringLiteral("SESSION_REVOKED"), QStringLiteral("DEVICE_REMOVED"),
            };
            if (rememberedSession_ && ended.contains(reasonCode)) clearRememberedCredentials(sessionServerId_);
        });
    connect(socketManager_, &network::SocketManager::reconnectRefused, this, [this] {
        if (rememberedSession_) clearRememberedCredentials(sessionServerId_);
    });

    connect(messageController_, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            emit dmIdentityProvisioningNeeded(accountId, pendingStorageSecret_, QByteArray());
            clearPendingSecrets();
        });

    connect(messageController_, &MessageController::loginFailed,
        this, [this](const QString&) {
            // Kept through a refusal that passes: what it holds is still good.
            if (pendingRememberFlag_ && !socketManager_->lastLoginRefusalPasses()) {
                clearRememberedCredentials(pendingRememberServerId_);
            }

            pendingRememberFlag_ = false;
            pendingRememberUsername_.clear();
            pendingRememberServerId_.clear();
            clearPendingSecrets();
        });
}

void AuthController::clearPendingSecrets() {
    synapsys::crypto::wipeOwned(pendingStorageSecret_);
    synapsys::crypto::wipeOwned(pendingDeviceKey_);
}

AuthController::RememberedLogin AuthController::loadRememberedLogin(const QString& serverId) {
    // A refresh still being stored is not read past, nor removed under.
    credentialPool().waitForDone();
    return readRememberedLogin(serverId);
}

AuthController::RememberedLogin AuthController::readRememberedLogin(const QString& serverId) {
    RememberedLogin out;
    QByteArray packed;
    if (!idShaped(serverId) || !utils::CredentialStore::load(storeKeyFor(serverId), packed)) return out;

    const QJsonObject o = QJsonDocument::fromJson(packed).object();
    synapsys::crypto::wipeOwned(packed);
    if (o.value("v").toInt() != kRememberedLoginVersion) return out;

    // All three, each in its shape, or none of them. No device key at all
    // is a shape too: the app lock's, which asks for the password.
    const QString token = o.value("resumeToken").toString();
    QByteArray deviceKey = QByteArray::fromBase64(o.value("deviceKey").toString().toLatin1());
    const QString accountId = o.value("accountId").toString();
    const bool keyShaped = deviceKey.isEmpty() || deviceKey.size() == network::LocalVault::kDeviceKeyBytes;
    if (!synapsys::auth::isResumeToken(token) || !keyShaped || !network::LocalVault::isAccountId(accountId)) {
        synapsys::crypto::wipeOwned(deviceKey);
        return out;
    }

    out.token = token;
    out.deviceKey = deviceKey;
    out.accountId = accountId;
    return out;
}

void AuthController::handleLogin() {
    // Read first: the disconnect below brings the login page back, which
    // empties the password field.
    const QString username = ui_->inputUname->text().trimmed();
    const QString password = ui_->inputPass->text();

    // Read once and gone from the form: a login page left open, or shown
    // again after a disconnect, holds no password for anyone to take.
    ui_->inputPass->clear();

    emit aboutToLogin();   // synchronous: AppController::disconnectFromServer runs before we continue

    if (username.isEmpty() || password.isEmpty()) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.body")
        );
        return;
    }

    signInTo(serverListController_->selectedServerId(), username, password, ui_->chkAutoLogin->isChecked());
}

bool AuthController::signInTo(const QString& serverId, const QString& username, const QString& password, bool remember) {
    model::SavedServer server;
    if (serverId.isEmpty() || !serverListController_->serverManager().find(serverId, server)) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.title"),
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.body")
        );
        return false;
    }

    QString storageSecret = storageSecretFor(password);

    // Judged now, while the password is at hand; only the verdict is kept until the login is through.
    pendingWeakPassword_ = !synapsys::utils::checkPassword(password, username).passes();

    // Only the wish is kept until the login is through: what is remembered
    // is what the login hands out, so a wrong password is never kept.
    pendingRememberFlag_     = remember;
    pendingRememberUsername_ = username;
    pendingRememberServerId_ = serverId;

    // The password itself: the credential can only be derived once the
    // server has proved which server it is, and has said the salt.
    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        password
    );

    // After: starting the connection ends any before it, which clears these.
    clearPendingSecrets();
    pendingStorageSecret_ = storageSecret;
    synapsys::crypto::wipeOwned(storageSecret);
    startWaiting(QCoreApplication::translate("AuthController", "label.signingIn"));
    return true;
}

void AuthController::handleRegister(const QString& username, const QString& password, const QString& inviteCode) {
    if (username.isEmpty() || password.isEmpty() || inviteCode.isEmpty()) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.missingRegisterFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingRegisterFields.body")
        );
        return;
    }

    const QString serverId = serverListController_->selectedServerId();
    model::SavedServer server;
    if (serverId.isEmpty() || !serverListController_->serverManager().find(serverId, server)) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.title"),
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.body")
        );
        return;
    }

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Register,
        username, password, inviteCode
    );

    // After: starting the connection ends any before it, which clears these.
    clearPendingSecrets();
    pendingStorageSecret_ = storageSecretFor(password);

    // What takes the time: the keys and the recovery details are made on this device.
    startWaiting(QCoreApplication::translate("AuthController", "label.creatingAccount") + QLatin1Char('\n')
                 + QCoreApplication::translate("AuthController", "label.creatingAccountDetail"));
}

void AuthController::startWaiting(const QString& label) {
    // After the connection is asked for: asking ends any connection before
    // this one, which stops the wait.
    // Over the cards, not the servers: those stay in sight, held still until it is over.
    if (!waiting_) waiting_ = new BusyOverlay(page_->stage());
    page_->setBusy(true);
    waiting_->start(label, 0, true);
}

void AuthController::stopWaiting() {
    if (waiting_) waiting_->stop();
    // The connection also ends when the window closes, after the page has gone.
    if (page_) page_->setBusy(false);
}

void AuthController::openRegistration() {
    page_->showRegister();

    // What the server says of its codes now, for the notice over the form: a
    // quick look, nothing sent but the handshake, and no warning if it is away.
    const QString serverId = serverListController_->selectedServerId();
    model::SavedServer server;
    if (!serverId.isEmpty() && serverListController_->serverManager().find(serverId, server) && !socketManager_->isConnected())
        socketManager_->connectAndAuthenticate(server.id, server.host, server.port, network::PostHandshakeAction::Probe);
}

bool AuthController::selectedServer(model::SavedServer& server) {
    const QString serverId = serverListController_->selectedServerId();
    if (serverId.isEmpty() || !serverListController_->serverManager().find(serverId, server)) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.title"),
            QCoreApplication::translate("AppController", "messageBox.noServerSelected.body")
        );
        return false;
    }
    return true;
}


void AuthController::openRecovery() {
    page_->showRecovery();
}

void AuthController::credentialsFor(const QStringList& passwords, QObject* context, std::function<void(QStringList)> done) const {
    socketManager_->credentialsFor(passwords, context, std::move(done));
}

bool AuthController::connected() const {
    return socketManager_->isConnected();
}

void AuthController::changePassword(const QString& userId, const QString& current, const QString& next) {
    // The vault is sealed under the domain-separated storage secret, not the
    // credential the server sees, which is derived on a worker (Argon2id).
    const QString oldSecret = storageSecretFor(current);
    const QString newSecret = storageSecretFor(next);
    credentialsFor({ current, next }, this, [this, userId, oldSecret, newSecret](const QStringList& hashes) {
        if (hashes.size() != 2 || hashes.at(0).isEmpty() || hashes.at(1).isEmpty() || !connected()) {
            emit passwordChangeFailed();
            return;
        }
        emit passwordChangeSubmitted(oldSecret, newSecret);
        socketManager_->sendUpdateProfile(userId, QString(), hashes.at(0), hashes.at(1), QString(), QString());
        emit passwordChangeSent(hashes.at(1));
    });
}

void AuthController::setApoptosisCode(const QString& password, const QString& code, bool own) {
    // The password typed, or the credential of the login or new password that is held for this.
    const bool typed = !password.isEmpty();
    credentialsFor(typed ? QStringList{ code, password } : QStringList{ code }, this, [this, typed, own](const QStringList& credentials) {
        // A typed password that gave no credential is refused, never answered with the held one.
        const QString code = typed && credentials.value(1).isEmpty() ? QString() : credentials.value(0);
        socketManager_->sendApoptosisSet(typed ? credentials.value(1) : QString(), code, own);
    });
}

void AuthController::removeApoptosisCode(const QString& password) {
    credentialsFor({ password }, this, [this](const QStringList& credentials) {
        socketManager_->sendApoptosisRemove(credentials.value(0));
    });
}

QByteArray AuthController::confirmRememberedLogin(const QString& accountId) {
    // The session is this server's now; remembered only if it is saved below.
    rememberedSession_ = false;
    sessionServerId_ = pendingRememberServerId_;

    // The token the login handed out, and the key that opens the vault
    // without the password: the one remembered already, or for a login
    // asked to be remembered now, a new one, wrapped once the vault is open.
    // With the app lock on there is no such key: the next start asks for the
    // password, and a wrap left from before the lock goes.
    const QString token = socketManager_->sessionResumeToken();
    QByteArray deviceKey;
    if (pendingRememberFlag_ && synapsys::auth::isResumeToken(token)) {
        const bool locked = utils::appLock::enabled(accountId);
        if (locked) network::LocalVault::removeDeviceWrap(accountId);
        else deviceKey = pendingDeviceKey_.isEmpty() ? network::LocalVault::newDeviceKey() : pendingDeviceKey_;
        if (!persistRememberedCredentials(pendingRememberServerId_, pendingRememberUsername_, accountId, token, deviceKey))
            synapsys::crypto::wipeOwned(deviceKey);
    } else {
        clearRememberedCredentials(pendingRememberServerId_);
    }

    // Asked once per login: a retry that follows only keeps the token up.
    pendingRememberFlag_ = false;
    pendingRememberUsername_.clear();
    pendingRememberServerId_.clear();
    return deviceKey;
}

bool AuthController::persistRememberedCredentials(
    const QString& serverId, const QString& username, const QString& accountId,
    const QString& resumeToken, const QByteArray& deviceKey)
{
    if (!idShaped(serverId)) return false;

    // Another account's remembered login on this server is given up for this
    // one, and with it the wrap its key opened.
    RememberedLogin before = loadRememberedLogin(serverId);
    if (!before.accountId.isEmpty() && before.accountId != accountId)
        network::LocalVault::removeDeviceWrap(before.accountId);
    synapsys::crypto::wipeOwned(before.deviceKey);

    // The secrets go to the OS credential store; only the non-secret half
    // stays in the settings file. Where there is no store nothing is kept.
    QByteArray packed = packRememberedLogin(resumeToken, deviceKey, accountId);
    const bool stored = utils::CredentialStore::store(storeKeyFor(serverId), packed, QLatin1String(kRememberedLoginLabel));
    synapsys::crypto::wipeOwned(packed);
    if (!stored) {
        qWarning() << "Could not save the remembered login to the credential store; not remembering it.";
        clearRememberedCredentials(serverId);
        return false;
    }

    rememberedSession_ = true;
    sessionServerId_ = serverId;

    // Only what is no secret: who it signs in as, and whether that asks for the password.
    QSettings settings;
    settings.setValue(groupFor(serverId) + QStringLiteral("/username"), username);
    settings.setValue(groupFor(serverId) + QStringLiteral("/asksPassword"), deviceKey.isEmpty());
    settings.setValue("auth/lastServerId", serverId);
    return true;
}

void AuthController::forgetRememberedLoginFor(const QString& serverId, const QString& username) {
    if (savedSignIn(serverId).username.compare(username, Qt::CaseInsensitive) != 0) return;
    clearRememberedCredentials(serverId);
}

void AuthController::forgetRememberedLogin() {
    clearRememberedCredentials(sessionServerId_);
}

void AuthController::forgetServer(const QString& serverId) {
    clearRememberedCredentials(serverId);
}

AuthController::SavedSignIn AuthController::savedSignIn(const QString& serverId) {
    SavedSignIn out;
    if (!idShaped(serverId)) return out;

    QSettings settings;
    out.username = settings.value(groupFor(serverId) + QStringLiteral("/username")).toString();
    out.asksPassword = out.username.isEmpty() || settings.value(groupFor(serverId) + QStringLiteral("/asksPassword"), true).toBool();
    return out;
}

void AuthController::forgetPendingLogin() {
    clearPendingSecrets();
}

void AuthController::refreshRememberedToken() {
    if (!rememberedSession_) return;
    const QString serverId = sessionServerId_;

    const QString token = socketManager_->sessionResumeToken();
    if (!synapsys::auth::isResumeToken(token)) return;

    // Off the UI thread: the store is a string of calls to the system's secret
    // service, and a locked keyring waits for the user, in the middle of the
    // login's frames. The answer comes back here; if this is gone by then the
    // watcher, its child, goes with it.
    auto* watcher = new QFutureWatcher<int>(this);
    connect(watcher, &QFutureWatcher<int>::finished, this, [this, watcher, serverId] {
        const int result = watcher->future().result();
        watcher->deleteLater();

        // The one saved is used up once this one is: kept, it would only end the
        // chain at the next start, as a token used again.
        if (result < 0) {
            qWarning() << "Could not save the remembered login's next token; not remembering it.";
            clearRememberedCredentials(serverId);
        }
    });

    // 0 nothing to refresh, 1 stored, -1 could not be.
    watcher->setFuture(QtConcurrent::run(&credentialPool(), [token, serverId] {
        RememberedLogin remembered = readRememberedLogin(serverId);
        if (remembered.token.isEmpty()) return 0;

        QByteArray packed = packRememberedLogin(token, remembered.deviceKey, remembered.accountId);
        synapsys::crypto::wipeOwned(remembered.deviceKey);
        const bool stored = utils::CredentialStore::store(storeKeyFor(serverId), packed, QLatin1String(kRememberedLoginLabel));
        synapsys::crypto::wipeOwned(packed);
        return stored ? 1 : -1;
    }));
}

void AuthController::clearRememberedCredentials(const QString& serverId) {
    if (serverId == sessionServerId_) rememberedSession_ = false;
    if (!idShaped(serverId)) return;

    // The wrap its key opened goes with it, so the key in the store, if a
    // copy of it survives anywhere, opens nothing.
    RememberedLogin remembered = loadRememberedLogin(serverId);
    if (!remembered.accountId.isEmpty()) network::LocalVault::removeDeviceWrap(remembered.accountId);
    synapsys::crypto::wipeOwned(remembered.deviceKey);

    utils::CredentialStore::remove(storeKeyFor(serverId));

    QSettings settings;
    settings.remove(groupFor(serverId));
}

void AuthController::moveDeviceLogin() {
    QSettings settings;
    const QString serverId = settings.value("auth/rememberedServerId").toString();
    const QString username = settings.value("auth/rememberedUsername").toString();
    QByteArray packed;
    const bool had = utils::CredentialStore::load(QLatin1String(kRememberedLoginKey), packed);
    if (!had && serverId.isEmpty() && username.isEmpty()) return;

    // To its server's place, as it was; one that cannot be stored there is put back and waits for the next start.
    // The old one goes first: where the store is a settings file (Windows), removing it would take the new
    // one, kept under it, too.
    if (had && idShaped(serverId) && !username.isEmpty()) {
        const QJsonObject o = QJsonDocument::fromJson(packed).object();
        const bool asksPassword = o.value("deviceKey").toString().isEmpty();
        utils::CredentialStore::remove(QLatin1String(kRememberedLoginKey));
        const bool moved = utils::CredentialStore::store(storeKeyFor(serverId), packed, QLatin1String(kRememberedLoginLabel));
        if (!moved) utils::CredentialStore::store(QLatin1String(kRememberedLoginKey), packed, QLatin1String(kRememberedLoginLabel));
        synapsys::crypto::wipeOwned(packed);
        if (!moved) return;

        settings.setValue(groupFor(serverId) + QStringLiteral("/username"), username);
        settings.setValue(groupFor(serverId) + QStringLiteral("/asksPassword"), asksPassword);
        settings.setValue("auth/lastServerId", serverId);
    }
    synapsys::crypto::wipeOwned(packed);

    // Not shaped to be moved: given up. Never once the new one is stored (see above).
    if (!had || !idShaped(serverId) || username.isEmpty()) utils::CredentialStore::remove(QLatin1String(kRememberedLoginKey));
    settings.remove("auth/autoLoginEnabled");
    settings.remove("auth/rememberedServerId");
    settings.remove("auth/rememberedUsername");
}

void AuthController::tryAutoLogin() {
    if (autoLoginAttempted_) return;
    autoLoginAttempted_ = true;
    moveDeviceLogin();

    // The server signed in to last, if it signs in by itself.
    QSettings settings;
    const QString serverId = settings.value("auth/lastServerId").toString();
    const QString username = savedSignIn(serverId).username;

    // Nothing usable in the store, or one kept by an older version, which
    // held what the password derives: typing the password once remembers
    // it afresh.
    RememberedLogin remembered = loadRememberedLogin(serverId);
    if (remembered.token.isEmpty()) {
        if (!username.isEmpty()) clearRememberedCredentials(serverId);
        return;
    }

    if (username.isEmpty()) {
        synapsys::crypto::wipeOwned(remembered.deviceKey);
        return;
    }

    model::SavedServer server;
    if (!serverListController_->serverManager().find(serverId, server)) { // server was removed since, can't auto-login
        synapsys::crypto::wipeOwned(remembered.deviceKey);
        return;
    }

    ui_->chkAutoLogin->setChecked(true);
    ui_->inputUname->setText(username); // cosmetic, so the field isn't blank if this silently fails

    // The app lock, or a login remembered while it was on: nothing opens the
    // vault without the password, so it is asked for before anything is sent.
    if (remembered.deviceKey.isEmpty() || utils::appLock::enabled(remembered.accountId)) {
        synapsys::crypto::wipeOwned(remembered.deviceKey);
        lockedServerId_ = serverId;
        emit launchLocked(remembered.accountId, username, server.name.isEmpty() ? server.host : server.name);
        return;
    }
    synapsys::crypto::wipeOwned(remembered.deviceKey);

    resumeOn(serverId);
}

bool AuthController::resumable(const QString& serverId) {
    if (savedSignIn(serverId).asksPassword) return false;
    RememberedLogin remembered = loadRememberedLogin(serverId);
    const bool usable = !remembered.token.isEmpty() && !remembered.deviceKey.isEmpty() && !utils::appLock::enabled(remembered.accountId);
    synapsys::crypto::wipeOwned(remembered.deviceKey);
    return usable;
}

bool AuthController::resumeOn(const QString& serverId) {
    const QString username = savedSignIn(serverId).username;
    model::SavedServer server;
    if (username.isEmpty() || !serverListController_->serverManager().find(serverId, server)) return false;

    // Only one that opens the vault by itself: anything else asks for the password first.
    RememberedLogin remembered = loadRememberedLogin(serverId);
    if (remembered.token.isEmpty() || remembered.deviceKey.isEmpty() || utils::appLock::enabled(remembered.accountId)) {
        synapsys::crypto::wipeOwned(remembered.deviceKey);
        return false;
    }

    pendingRememberFlag_     = true;
    pendingRememberUsername_ = username;
    pendingRememberServerId_ = serverId;

    socketManager_->connectWithResumeToken(server.id, server.host, server.port, username, remembered.token);

    // After: starting the connection ends any before it, which clears these.
    clearPendingSecrets();
    pendingDeviceKey_ = remembered.deviceKey;
    synapsys::crypto::wipeOwned(remembered.deviceKey);
    startWaiting(QCoreApplication::translate("AuthController", "label.signingIn"));
    return true;
}

void AuthController::resumeUnlocked(const QString& storageSecret) {
    const QString serverId = lockedServerId_;
    lockedServerId_.clear();

    const QString username = savedSignIn(serverId).username;
    model::SavedServer server;
    if (serverId.isEmpty() || username.isEmpty() || !serverListController_->serverManager().find(serverId, server)) return;

    // Read again: the one the lock was shown for, unless something forgot it since.
    RememberedLogin remembered = loadRememberedLogin(serverId);
    synapsys::crypto::wipeOwned(remembered.deviceKey);
    if (remembered.token.isEmpty()) return;

    pendingRememberFlag_     = true;
    pendingRememberUsername_ = username;
    pendingRememberServerId_ = serverId;

    socketManager_->connectWithResumeToken(server.id, server.host, server.port, username, remembered.token);

    // After: starting the connection ends any before it, which clears these.
    // The password opens the vault this time, as at a sign-in.
    clearPendingSecrets();
    pendingStorageSecret_ = storageSecret;
    startWaiting(QCoreApplication::translate("AuthController", "label.signingIn"));
}

void AuthController::rewrapRememberedLogin(const QString& accountId, const QByteArray& masterKey) {
    if (!rememberedSession_) return;

    RememberedLogin remembered = loadRememberedLogin(sessionServerId_);
    if (!remembered.token.isEmpty() && remembered.accountId == accountId && !remembered.deviceKey.isEmpty()) {
        try {
            network::LocalVault::setDeviceWrap(accountId, masterKey, remembered.deviceKey);
        } catch (const std::exception& e) {
            // Not fatal: the next start asks for the password.
            qWarning() << "Could not wrap the new local key for the remembered login:" << e.what();
        }
    }
    synapsys::crypto::wipeOwned(remembered.deviceKey);
}

void AuthController::setRememberedLoginLocked(const QString& accountId, bool locked, const QByteArray& masterKey) {
    if (!rememberedSession_) return;
    const QString serverId = sessionServerId_;

    RememberedLogin remembered = loadRememberedLogin(serverId);
    if (remembered.token.isEmpty() || remembered.accountId != accountId) {
        synapsys::crypto::wipeOwned(remembered.deviceKey);
        return;
    }

    // Locked: the wrap goes before the key is forgotten, so no copy of the
    // key opens anything. Unlocked: a new key, wrapped before it is saved.
    QByteArray deviceKey;
    if (locked) {
        network::LocalVault::removeDeviceWrap(accountId);
    } else if (remembered.deviceKey.isEmpty()) {
        deviceKey = network::LocalVault::newDeviceKey();
        try {
            network::LocalVault::setDeviceWrap(accountId, masterKey, deviceKey);
        } catch (const std::exception& e) {
            // Not fatal: the next start asks for the password.
            qWarning() << "Could not add the remembered login's wrap:" << e.what();
            synapsys::crypto::wipeOwned(deviceKey);
        }
    } else {
        deviceKey = remembered.deviceKey;
    }
    synapsys::crypto::wipeOwned(remembered.deviceKey);

    QByteArray packed = packRememberedLogin(remembered.token, deviceKey, accountId);
    const bool asksPassword = deviceKey.isEmpty();
    synapsys::crypto::wipeOwned(deviceKey);
    const bool stored = utils::CredentialStore::store(storeKeyFor(serverId), packed, QLatin1String(kRememberedLoginLabel));
    synapsys::crypto::wipeOwned(packed);
    if (!stored) {
        qWarning() << "Could not save the remembered login; not remembering it.";
        clearRememberedCredentials(serverId);
        return;
    }
    QSettings().setValue(groupFor(serverId) + QStringLiteral("/asksPassword"), asksPassword);
}

} // namespace synapsys::controller
