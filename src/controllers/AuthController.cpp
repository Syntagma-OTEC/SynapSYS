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

#include "src/utils/CredentialStore.h"

#include <QJsonDocument>
#include <QJsonObject>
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
            emit dmIdentityProvisioningNeeded(user.accountId(), pendingStorageSecret_, pendingLegacySecret_);
            clearPendingSecrets();
        });

    connect(messageController_, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            emit dmIdentityProvisioningNeeded(accountId, pendingStorageSecret_, pendingLegacySecret_);
            clearPendingSecrets();
        });

    connect(messageController_, &MessageController::loginFailed,
        this, [this](const QString&) {
            if (pendingRememberFlag_) {
                clearRememberedCredentials();
            }
            pendingRememberFlag_ = false;
            pendingRememberUsername_.clear();
            pendingRememberPasswordHash_.clear();
            pendingRememberStorageSecret_.fill(QChar(u'0'));
            pendingRememberStorageSecret_.clear();
            pendingRememberServerId_.clear();
            clearPendingSecrets();
        });
}

void AuthController::clearPendingSecrets() {
    pendingStorageSecret_.fill(QChar(u'0'));
    pendingStorageSecret_.clear();
    pendingLegacySecret_.fill(QChar(u'0'));
    pendingLegacySecret_.clear();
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

    const QString passwordHash  = QString::fromStdString(hashPassword(password.toStdString()));
    const QString storageSecret = QString::fromStdString(storageSecretFor(password.toStdString()));

    // stash intent, written to qsettings once login is confirmed
    // successful via confirmRememberedLogin(), so a wrong password is never persisted,
    pendingRememberFlag_          = ui_->chkAutoLogin->isChecked();
    pendingRememberUsername_      = username;
    pendingRememberPasswordHash_  = passwordHash;
    pendingRememberStorageSecret_ = storageSecret;
    pendingRememberServerId_      = serverId;

    // The transport hash was the storage secret until now, so it is offered as
    // the fallback that opens an older vault exactly once.
    pendingStorageSecret_ = storageSecret;
    pendingLegacySecret_  = passwordHash;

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

    const QString passwordHash  = QString::fromStdString(hashPassword(password.toStdString()));
    pendingStorageSecret_ = QString::fromStdString(storageSecretFor(password.toStdString()));
    pendingLegacySecret_.clear();

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Register,
        username, passwordHash, inviteCode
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
                     const QString& newPassword) {
            const QString newHash   = QString::fromStdString(hashPassword(newPassword.toStdString()));
            const QString newSecret = QString::fromStdString(storageSecretFor(newPassword.toStdString()));
            // Emitted before the request goes out, so the handler is holding the code by
            // the time the server answers.
            emit backupCodeRecoverySubmitted(accountId, code, newSecret);
            socketManager_->sendBackupCodeRecovery(accountId, code, newHash);
        });

    connect(&dialog, &RecoveryDialog::seedPhraseRecoveryRequested,
        this, [this](const QString& accountId,
                     const QStringList& phrase,
                     const QString& newPassword) {
            const QString newHash = QString::fromStdString(hashPassword(newPassword.toStdString()));
            emit seedPhraseRecoverySubmitted(accountId);
            socketManager_->sendSeedPhraseRecoveryRequest(accountId, phrase, newHash);
        });

    dialog.exec();
}

void AuthController::confirmRememberedLogin() {
    if (pendingRememberFlag_) {
        persistRememberedCredentials(
            pendingRememberServerId_, pendingRememberUsername_,
            pendingRememberPasswordHash_, pendingRememberStorageSecret_
        );
    } else {
        clearRememberedCredentials();
    }
    pendingRememberUsername_.clear();
    pendingRememberPasswordHash_.clear();
    pendingRememberStorageSecret_.fill(QChar(u'0'));
    pendingRememberStorageSecret_.clear();
    pendingRememberServerId_.clear();
}

namespace {
    constexpr auto kRememberedLoginKey = "remembered-login";

    QByteArray packSecrets(const QString& passwordHash, const QString& storageSecret) {
        QJsonObject o;
        o["passwordHash"]  = passwordHash;
        o["storageSecret"] = storageSecret;
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }
}

void AuthController::persistRememberedCredentials(
    const QString& serverId, const QString& username,
    const QString& passwordHash, const QString& storageSecret)
{
    // The secrets go to the OS credential store; only the non-secret half
    // stays in the settings file. If there is no store, CredentialStore keeps
    // them in the settings file itself and says so on the log.
    if (!utils::CredentialStore::store(QLatin1String(kRememberedLoginKey),
                                       packSecrets(passwordHash, storageSecret),
                                       QStringLiteral("SynapSYS remembered login"))) {
        qWarning() << "Could not save the remembered login to the credential store; not remembering it.";
        clearRememberedCredentials();
        return;
    }

    QSettings settings;
    settings.setValue("auth/autoLoginEnabled", true);
    settings.setValue("auth/rememberedServerId", serverId);
    settings.setValue("auth/rememberedUsername", username);
    settings.remove("auth/rememberedPasswordHash");
    settings.remove("auth/rememberedStorageSecret");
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
    settings.remove("auth/rememberedPasswordHash");
    settings.remove("auth/rememberedStorageSecret");
}

void AuthController::tryAutoLogin() {
    if (autoLoginAttempted_) return;
    autoLoginAttempted_ = true;

    QSettings settings;
    if (!settings.value("auth/autoLoginEnabled", false).toBool()) return;

    const QString serverId = settings.value("auth/rememberedServerId").toString();
    const QString username = settings.value("auth/rememberedUsername").toString();

    QString passwordHash, storageSecret;
    QByteArray packed;
    if (utils::CredentialStore::load(QLatin1String(kRememberedLoginKey), packed)) {
        const QJsonObject o = QJsonDocument::fromJson(packed).object();
        passwordHash  = o.value("passwordHash").toString();
        storageSecret = o.value("storageSecret").toString();
    } else {
        // A login remembered before the credential store: read it from the
        // settings file once, move it, and clear it from there.
        passwordHash  = settings.value("auth/rememberedPasswordHash").toString();
        storageSecret = settings.value("auth/rememberedStorageSecret").toString();
        if (!passwordHash.isEmpty()
            && utils::CredentialStore::store(QLatin1String(kRememberedLoginKey),
                                             packSecrets(passwordHash, storageSecret),
                                             QStringLiteral("SynapSYS remembered login"))) {
            settings.remove("auth/rememberedPasswordHash");
            settings.remove("auth/rememberedStorageSecret");
        }
    }

    if (serverId.isEmpty() || username.isEmpty() || passwordHash.isEmpty()) return;

    model::SavedServer server;
    if (!serverListController_->serverManager().find(serverId, server)) return; // server was removed since, can't auto-login

    ui_->chkAutoLogin->setChecked(true);
    ui_->inputUname->setText(username); // cosmetic, so the field isn't blank if this silently fails

    pendingRememberFlag_          = true;
    pendingRememberUsername_      = username;
    pendingRememberPasswordHash_  = passwordHash;
    pendingRememberStorageSecret_ = storageSecret.isEmpty() ? passwordHash : storageSecret;
    pendingRememberServerId_      = serverId;

    // A login remembered before the storage secret had its own domain has only
    // the transport hash, which was the secret then. It opens the vault once as
    // the legacy secret and is replaced by the real one on the way through.
    pendingStorageSecret_ = storageSecret.isEmpty() ? passwordHash : storageSecret;
    pendingLegacySecret_  = passwordHash;

    socketManager_->connectAndAuthenticate(
        server.id, server.host, server.port,
        network::PostHandshakeAction::Login,
        username,
        passwordHash
    );
}

} // namespace synapsys::controller