#include "AuthController.h"

#include "src/session/ClientSession.h"
#include "src/utils/PasswordPolicy.h"
#include "src/network/SocketManager.h"
#include "src/network/ServerManager.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/ServerListController.h"
#include "src/ui/pages/LoginPage.h"
#include "src/ui/pages/login/RecoveryForm.h"
#include "src/ui/pages/login/RegisterForm.h"
#include "src/ui/components/elements/BusyOverlay/BusyOverlay.h"
#include "src/utils/AuthUtils.h"
#include "src/utils/LoginCredential.h"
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
            // A login the user asked for has its server noted; a retry does not.
            if (!pendingRememberServerId_.isEmpty()) confirmRememberedLogin();
            else refreshRememberedToken();

            emit dmIdentityProvisioningNeeded(user.accountId(), pendingStorageSecret_);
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
                QStringLiteral("PASSWORD_CHANGED"), QStringLiteral("SESSION_REVOKED"),
            };
            if (rememberedSession_ && ended.contains(reasonCode)) clearRememberedCredentials();
        });
    connect(socketManager_, &network::SocketManager::reconnectRefused, this, [this] {
        if (rememberedSession_) clearRememberedCredentials();
    });

    connect(messageController_, &MessageController::registerSuccessful,
        this, [this](const User& user, const QString& accountId) {
            Q_UNUSED(user);
            emit dmIdentityProvisioningNeeded(accountId, pendingStorageSecret_);
            clearPendingSecrets();
        });

    connect(messageController_, &MessageController::loginFailed,
        this, [this](const QString&) {
            // Kept through a refusal that passes: what it holds is still good.
            if (pendingRememberFlag_ && !socketManager_->lastLoginRefusalPasses()) {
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

    // Judged now, while the password is at hand; only the verdict is kept until the login is through.
    pendingWeakPassword_ = !synapsys::utils::checkPassword(password, username).passes();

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
    // The token the login handed out, or, from a server without them, the
    // credential the login was made with, which is only known once the
    // server has said the salt.
    const QString token = socketManager_->sessionResumeToken();
    const QString credential = token.isEmpty() ? socketManager_->sessionCredential() : QString();
    if (pendingRememberFlag_ && (!token.isEmpty() || !credential.isEmpty())) {
        persistRememberedCredentials(
            pendingRememberServerId_, pendingRememberUsername_,
            token, credential, pendingRememberStorageSecret_
        );
    } else {
        clearRememberedCredentials();
    }

    // Asked once per login: a retry that follows only keeps the token up.
    pendingRememberFlag_ = false;
    pendingRememberUsername_.clear();
    pendingRememberStorageSecret_.fill(QChar(u'0'));
    pendingRememberStorageSecret_.clear();
    pendingRememberServerId_.clear();
}

namespace {
    constexpr auto kRememberedLoginKey = "remembered-login";

    /**
     * @brief What a remembered login holds: a resume token.
     *
     * Version 2 held the credential of LoginCredential.h, and still does for
     * a server that hands out no tokens; it is read, and replaced by a token
     * at the first login with one. Anything else in the store is forgotten
     * rather than used.
     */
    constexpr int kRememberedLoginVersion = 3;

    /** @brief The version that holds the credential. */
    constexpr int kRememberedCredentialVersion = 2;

    QByteArray packSecrets(const QString& resumeToken, const QString& credential, const QString& storageSecret) {
        QJsonObject o;
        if (!resumeToken.isEmpty()) {
            o["v"]           = kRememberedLoginVersion;
            o["resumeToken"] = resumeToken;
        } else {
            o["v"]          = kRememberedCredentialVersion;
            o["credential"] = credential;
        }
        o["storageSecret"] = storageSecret;
        return QJsonDocument(o).toJson(QJsonDocument::Compact);
    }

    /** @brief Overwrites a buffer that held a secret. */
    void wipeBytes(QByteArray& bytes) {
        if (bytes.isEmpty()) return;
        bytes.detach();
        sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
        bytes.clear();
    }
}

void AuthController::persistRememberedCredentials(
    const QString& serverId, const QString& username,
    const QString& resumeToken, const QString& credential, const QString& storageSecret)
{
    // The secrets go to the OS credential store; only the non-secret half
    // stays in the settings file. If there is no store, CredentialStore keeps
    // them in the settings file itself and says so on the log.
    QByteArray packed = packSecrets(resumeToken, credential, storageSecret);
    const bool stored = utils::CredentialStore::store(QLatin1String(kRememberedLoginKey), packed,
                                                      QStringLiteral("SynapSYS remembered login"));
    wipeBytes(packed);
    if (!stored) {
        qWarning() << "Could not save the remembered login to the credential store; not remembering it.";
        clearRememberedCredentials();
        return;
    }

    rememberedSession_ = true;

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

void AuthController::refreshRememberedToken() {
    if (!rememberedSession_) return;

    const QString token = socketManager_->sessionResumeToken();
    if (token.isEmpty()) return;

    QByteArray packed;
    if (!utils::CredentialStore::load(QLatin1String(kRememberedLoginKey), packed)) return;

    QJsonObject o = QJsonDocument::fromJson(packed).object();
    wipeBytes(packed);
    if (o.value("v").toInt() != kRememberedLoginVersion) return;

    o["resumeToken"] = token;
    packed = QJsonDocument(o).toJson(QJsonDocument::Compact);
    const bool stored = utils::CredentialStore::store(QLatin1String(kRememberedLoginKey), packed,
                                                      QStringLiteral("SynapSYS remembered login"));
    wipeBytes(packed);

    // The one saved is used up once this one is: kept, it would only end the
    // chain at the next start, as a token used again.
    if (!stored) {
        qWarning() << "Could not save the remembered login's next token; not remembering it.";
        clearRememberedCredentials();
    }
}

void AuthController::clearRememberedCredentials() {
    rememberedSession_ = false;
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

    QString token, credential, storageSecret;
    QByteArray packed;
    if (utils::CredentialStore::load(QLatin1String(kRememberedLoginKey), packed)) {
        const QJsonObject o = QJsonDocument::fromJson(packed).object();
        const int version = o.value("v").toInt();
        if (version == kRememberedLoginVersion) {
            token = o.value("resumeToken").toString();
            if (!synapsys::auth::isResumeToken(token)) token.clear();
        } else if (version == kRememberedCredentialVersion) {
            credential = o.value("credential").toString();
        }
        if (!token.isEmpty() || !credential.isEmpty()) storageSecret = o.value("storageSecret").toString();
        wipeBytes(packed);
    }

    // Nothing usable in the store: typing the password once remembers it afresh.
    if ((token.isEmpty() && credential.isEmpty()) || storageSecret.isEmpty()) {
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

    if (!token.isEmpty())
        socketManager_->connectWithResumeToken(server.id, server.host, server.port, username, token);
    else
        socketManager_->connectWithCredential(server.id, server.host, server.port, username, credential);
    startWaiting(QCoreApplication::translate("AuthController", "label.signingIn"));
}

} // namespace synapsys::controller