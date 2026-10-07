#include "AuthController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/ServerManager.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/ServerListController.h"
#include "src/ui/pages/LoginPage.h"
#include "src/ui/pages/login/RecoveryForm.h"
#include "src/ui/pages/login/RegisterForm.h"
#include "src/ui/components/elements/BusyOverlay/BusyOverlay.h"
#include "src/utils/AuthUtils.h"
#include "src/model/User.h"
#include "ui_loginPage.h"

#include "src/utils/CredentialStore.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QCoreApplication>

#include <sodium.h>

using synapsys::model::User;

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

    connect(page_->recoveryForm(), &RecoveryForm::backupCodeRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& code,
                     const QString& newPassword) {
            model::SavedServer server;
            if (!selectedServer(server)) return;

            const QString newSecret = QString::fromStdString(storageSecretFor(newPassword.toStdString()));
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
            confirmRememberedLogin();
            emit dmIdentityProvisioningNeeded(user.accountId(), pendingStorageSecret_);
            clearPendingSecrets();
        });

    connect(messageController_, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            emit dmIdentityProvisioningNeeded(accountId, pendingStorageSecret_);
            clearPendingSecrets();
        });

    connect(messageController_, &MessageController::loginFailed,
        this, [this](const QString&) {
            if (pendingRememberFlag_) {
                clearRememberedCredentials();
            }

            pendingRememberFlag_ = false;
            pendingRememberUsername_.clear();
            pendingRememberStorageSecret_.fill(QChar(u'0'));
            pendingRememberStorageSecret_.clear();
            pendingRememberServerId_.clear();
            clearPendingSecrets();
        });
}

void AuthController::clearPendingSecrets() {
    pendingStorageSecret_.fill(QChar(u'0'));
    pendingStorageSecret_.clear();
}

void AuthController::handleLogin() {
    emit aboutToLogin();   // synchronous: AppController::disconnectFromServer runs before we continue

    const QString username = ui_->inputUname->text().trimmed();
    const QString password = ui_->inputPass->text();

    if (username.isEmpty() || password.isEmpty()) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.title"),
            QCoreApplication::translate("AppController", "messageBox.missingLoginFields.body")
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

    const QString storageSecret = QString::fromStdString(storageSecretFor(password.toStdString()));

    // stash intent, written to qsettings once login is confirmed
    // successful via confirmRememberedLogin(), so a wrong password is never persisted,
    pendingRememberFlag_          = ui_->chkAutoLogin->isChecked();
    pendingRememberUsername_      = username;
    pendingRememberStorageSecret_ = storageSecret;
    pendingRememberServerId_      = serverId;

    pendingStorageSecret_ = storageSecret;

    // The password itself: the credential can only be derived once the
    // server has proved which server it is, and has said the salt.
    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        password
    );
    startWaiting(QCoreApplication::translate("AuthController", "label.signingIn"));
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

    pendingStorageSecret_ = QString::fromStdString(storageSecretFor(password.toStdString()));

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Register,
        username, password, inviteCode
    );

    startWaiting(QCoreApplication::translate("AuthController", "label.creatingAccount"));
}

void AuthController::startWaiting(const QString& label) {
    // After the connection is asked for: asking ends any connection before
    // this one, which stops the wait.
    if (!waiting_) waiting_ = new BusyOverlay(page_);
    waiting_->start(label, 0, true);
}

void AuthController::stopWaiting() {
    if (waiting_) waiting_->stop();
}

void AuthController::openRegistration() {
    page_->showRegister();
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

void AuthController::confirmRememberedLogin() {
    // The credential the login was made with, which is only known once the
    // server has said the salt.
    const QString credential = socketManager_->sessionCredential();
    if (pendingRememberFlag_ && !credential.isEmpty()) {
        persistRememberedCredentials(
            pendingRememberServerId_, pendingRememberUsername_,
            credential, pendingRememberStorageSecret_
        );
    } else {
        clearRememberedCredentials();
    }

    pendingRememberUsername_.clear();
    pendingRememberStorageSecret_.fill(QChar(u'0'));
    pendingRememberStorageSecret_.clear();
    pendingRememberServerId_.clear();
}

namespace {
    constexpr auto kRememberedLoginKey = "remembered-login";

    /**
     * @brief What a remembered login holds, as of the bound credential.
     *
     * It holds the credential of LoginCredential.h. Anything else in the
     * store is forgotten rather than used.
     */
    constexpr int kRememberedLoginVersion = 2;

    QByteArray packSecrets(const QString& credential, const QString& storageSecret) {
        QJsonObject o;
        o["v"]             = kRememberedLoginVersion;
        o["credential"]    = credential;
        o["storageSecret"] = storageSecret;
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }
}

void AuthController::persistRememberedCredentials(
    const QString& serverId, const QString& username,
    const QString& credential, const QString& storageSecret)
{
    // The secrets go to the OS credential store; only the non-secret half
    // stays in the settings file. If there is no store, CredentialStore keeps
    // them in the settings file itself and says so on the log.
    if (!utils::CredentialStore::store(QLatin1String(kRememberedLoginKey),
                                       packSecrets(credential, storageSecret),
                                       QStringLiteral("SynapSYS remembered login"))) {
        qWarning() << "Could not save the remembered login to the credential store; not remembering it.";
        clearRememberedCredentials();
        return;
    }

    QSettings settings;
    settings.setValue("auth/autoLoginEnabled", true);
    settings.setValue("auth/rememberedServerId", serverId);
    settings.setValue("auth/rememberedUsername", username);
}

void AuthController::forgetRememberedLoginFor(const QString& serverId, const QString& username) {
    QSettings settings;
    if (settings.value("auth/rememberedServerId").toString() != serverId) return;
    if (settings.value("auth/rememberedUsername").toString().compare(username, Qt::CaseInsensitive) != 0) return;
    clearRememberedCredentials();
}

void AuthController::clearRememberedCredentials() {
    utils::CredentialStore::remove(QLatin1String(kRememberedLoginKey));

    QSettings settings;
    settings.remove("auth/autoLoginEnabled");
    settings.remove("auth/rememberedServerId");
    settings.remove("auth/rememberedUsername");
}

void AuthController::tryAutoLogin() {
    if (autoLoginAttempted_) return;
    autoLoginAttempted_ = true;

    QSettings settings;
    if (!settings.value("auth/autoLoginEnabled", false).toBool()) return;

    const QString serverId = settings.value("auth/rememberedServerId").toString();
    const QString username = settings.value("auth/rememberedUsername").toString();

    QString credential, storageSecret;
    QByteArray packed;
    if (utils::CredentialStore::load(QLatin1String(kRememberedLoginKey), packed)) {
        const QJsonObject o = QJsonDocument::fromJson(packed).object();
        if (o.value("v").toInt() == kRememberedLoginVersion) {
            credential    = o.value("credential").toString();
            storageSecret = o.value("storageSecret").toString();
        }
        sodium_memzero(packed.data(), static_cast<size_t>(packed.size()));
    }

    // Nothing usable in the store: typing the password once remembers it afresh.
    if (credential.isEmpty() || storageSecret.isEmpty()) {
        clearRememberedCredentials();
        return;
    }

    if (serverId.isEmpty() || username.isEmpty()) return;

    model::SavedServer server;
    if (!serverListController_->serverManager().find(serverId, server)) return; // server was removed since, can't auto-login

    ui_->chkAutoLogin->setChecked(true);
    ui_->inputUname->setText(username); // cosmetic, so the field isn't blank if this silently fails

    pendingRememberFlag_          = true;
    pendingRememberUsername_      = username;
    pendingRememberStorageSecret_ = storageSecret;
    pendingRememberServerId_      = serverId;

    pendingStorageSecret_ = storageSecret;

    socketManager_->connectWithCredential(server.id, server.host, server.port, username, credential);
    startWaiting(QCoreApplication::translate("AuthController", "label.signingIn"));
}

} // namespace synapsys::controller