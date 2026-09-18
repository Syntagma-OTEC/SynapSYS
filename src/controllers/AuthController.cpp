#include "AuthController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/network/ServerManager.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/ServerListController.h"
#include "src/ui/components/dialogs/RegisterDialog.h"
#include "src/ui/components/dialogs/RecoveryDialog.h"
#include "src/utils/AuthUtils.h"
#include "src/model/User.h"
#include "ui_mainwindow.h"

#include <QSettings>
#include <QCoreApplication>

using synapsys::model::User;

namespace synapsys::controller {

AuthController::AuthController(
    Ui::MainWindow*         ui,
    MessageController*      messageController,
    network::SocketManager* socketManager,
    session::ClientSession* session,
    ServerListController*   serverListController,
    ui::IUserPrompts*       prompts,
    QMainWindow*            mainWindow,
    QObject*                parent
)
    : QObject(parent),
      ui_(ui),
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
            this, &AuthController::openRecoveryDialog);

    connect(messageController_, &MessageController::loginSuccessful,
        this, [this](const User& user) {
            confirmRememberedLogin();
            emit dmIdentityProvisioningNeeded(user.accountId(), pendingStorageSecret_);
            pendingStorageSecret_.fill(QChar(u'0'));
            pendingStorageSecret_.clear();
        });

    connect(messageController_, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            emit dmIdentityProvisioningNeeded(accountId, pendingStorageSecret_);
            pendingStorageSecret_.fill(QChar(u'0'));
            pendingStorageSecret_.clear();
        });

    connect(messageController_, &MessageController::loginFailed,
        this, [this](const QString&) {
            if (pendingRememberFlag_) {
                clearRememberedCredentials();
            }
            pendingRememberFlag_ = false;
            pendingRememberUsername_.clear();
            pendingRememberPasswordHash_.clear();
            pendingRememberServerId_.clear();
            pendingStorageSecret_.fill(QChar(u'0'));
            pendingStorageSecret_.clear();
        });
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

    const QString passwordHash = QString::fromStdString(hashPassword(password.toStdString()));

    // stash intent, written to qsettings once login is confirmed
    // successful via confirmRememberedLogin(), so a wrong password is never persisted,
    pendingRememberFlag_         = ui_->chkAutoLogin->isChecked();
    pendingRememberUsername_     = username;
    pendingRememberPasswordHash_ = passwordHash;
    pendingRememberServerId_     = serverId;

    pendingStorageSecret_ = passwordHash;

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        passwordHash
    );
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

    // RegisterDialog::getPassword() already hashes, so `password` here is the
    // storage secret, not the typed password - the parameter name is a
    // holdover.
    pendingStorageSecret_ = password;

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Register,
        username, password, inviteCode
    );
}

void AuthController::openRegisterDialog() {
    RegisterDialog dialog(mainWindow_);
    if (dialog.exec() == QDialog::Accepted)
        handleRegister(dialog.getUsername(), dialog.getPassword(), dialog.getInviteCode());
}

void AuthController::openRecoveryDialog() {
    RecoveryDialog dialog(mainWindow_);

    connect(&dialog, &RecoveryDialog::backupCodeRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& code,
                     const QString& newHash) {
            // Emitted before the request goes out so the handler is holding the
            // code by the time the server answers. newHash is the storage
            // secret, same as everywhere else.
            emit backupCodeRecoverySubmitted(accountId, code, newHash);
            socketManager_->sendBackupCodeRecovery(accountId, code, newHash);
        });

    connect(&dialog, &RecoveryDialog::seedPhraseRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& username,
                     const QStringList& phrase,
                     const QString& newHash) {
            emit seedPhraseRecoverySubmitted(accountId);
            socketManager_->sendSeedPhraseRecoveryRequest(
                accountId, username, phrase, newHash);
        });

    dialog.exec();
}

void AuthController::confirmRememberedLogin() {
    if (pendingRememberFlag_) {
        persistRememberedCredentials(
            pendingRememberServerId_, pendingRememberUsername_, pendingRememberPasswordHash_
        );
    } else {
        clearRememberedCredentials();
    }
    pendingRememberUsername_.clear();
    pendingRememberPasswordHash_.clear();
    pendingRememberServerId_.clear();
}

void AuthController::persistRememberedCredentials(
    const QString& serverId, const QString& username, const QString& passwordHash)
{
    QSettings settings;
    settings.setValue("auth/autoLoginEnabled", true);
    settings.setValue("auth/rememberedServerId", serverId);
    settings.setValue("auth/rememberedUsername", username);
    settings.setValue("auth/rememberedPasswordHash", passwordHash);
}

void AuthController::clearRememberedCredentials() {
    QSettings settings;
    settings.remove("auth/autoLoginEnabled");
    settings.remove("auth/rememberedServerId");
    settings.remove("auth/rememberedUsername");
    settings.remove("auth/rememberedPasswordHash");
}

void AuthController::tryAutoLogin() {
    if (autoLoginAttempted_) return;
    autoLoginAttempted_ = true;

    QSettings settings;
    if (!settings.value("auth/autoLoginEnabled", false).toBool()) return;

    const QString serverId     = settings.value("auth/rememberedServerId").toString();
    const QString username     = settings.value("auth/rememberedUsername").toString();
    const QString passwordHash = settings.value("auth/rememberedPasswordHash").toString();

    if (serverId.isEmpty() || username.isEmpty() || passwordHash.isEmpty()) return;

    model::SavedServer server;
    if (!serverListController_->serverManager().find(serverId, server)) return; // server was removed since, can't auto-login

    ui_->chkAutoLogin->setChecked(true);
    ui_->inputUname->setText(username); // cosmetic, so the field isn't blank if this silently fails

    pendingRememberFlag_         = true;
    pendingRememberUsername_     = username;
    pendingRememberPasswordHash_ = passwordHash;
    pendingRememberServerId_     = serverId;

    // The remembered hash *is* the storage secret. Not setting this is why
    // auto-login used to come up with no DM identity at all: ensureDmIdentity
    // saw an empty secret and returned before doing anything.
    pendingStorageSecret_ = passwordHash;

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        passwordHash
    );
}

} // namespace synapsys::controller