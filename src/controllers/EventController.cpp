#include "EventController.h"
#include "ui_mainwindow.h"
#include "src/ui/components/dialogs/RegistrationSuccessDialog.h"
#include "src/ui/components/dialogs/BackupCodesDialog.h"
#include "src/ui/components/models/UiMessageModel.h"
#include <QDebug>
#include <QStandardItem>

#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/utils/NCCrypt.h"
#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"


using synapsys::controller::EventController;

EventController::EventController(
    Ui::MainWindow* ui,
    UiController* uiController,
    MessageController* messageController,
    SocketManager* socketManager,
    session::ClientSession* session,
    ui::IUserPrompts* prompts,
    QMainWindow* mainWindow,
    QObject* parent
) :
    QObject(parent),
    ui(ui),
    uiController(uiController),
    messageController(messageController),
    socketManager(socketManager),
    session_(session),
    prompts_(prompts),
    mainWindow(mainWindow)
{
    Q_ASSERT(session_);
    Q_ASSERT(prompts_);
}

void EventController::connectSignals() {
    connect(messageController, &MessageController::loginSuccessful,
            this, &EventController::onLoginSuccessful);
    connect(messageController, &MessageController::loginFailed,
            this, &EventController::onLoginFailed);
    connect(messageController, &MessageController::registerFailed,
            this, &EventController::onRegisterFailed);
    connect(messageController, &MessageController::updateSuccessful,
            this, &EventController::onUpdateSuccessful);
    connect(messageController, &MessageController::updateFailed,
            this, &EventController::onUpdateFailed);
    connect(messageController, &MessageController::logoutReceived,
            this, &EventController::onLogoutReceived);
    connect(messageController, &MessageController::chatMessageReceived,
            this, &EventController::onChatMessageReceived);
    connect(messageController, &MessageController::channelHistoryReceived,
            this, &EventController::onChannelHistoryReceived);
    connect(messageController, &MessageController::userListUpdated,
            this, &EventController::onUserListUpdated);
    connect(messageController, &MessageController::avatarsNeeded,
            socketManager, &SocketManager::requestAvatars);
    connect(socketManager, &SocketManager::reconnecting,
            this, &EventController::onReconnecting);
    connect(socketManager, &SocketManager::reconnected,
            this, &EventController::onReconnected);
    connect(socketManager, &SocketManager::reconnectAbandoned,
            this, &EventController::onReconnectAbandoned);
    connect(messageController, &MessageController::systemMessageReceived,
            this, &EventController::onSystemMessageReceived);
    connect(messageController, &MessageController::serverBroadcastReceived,
            this, &EventController::onServerBroadcastReceived);
    connect(messageController, &MessageController::channelMappingsReceived,
            this, &EventController::onChannelMappingsReceived);
    connect(messageController, &MessageController::channelsLoaded,
            this, &EventController::onChannelsLoaded);
    connect(messageController, &MessageController::recoverySuccessful,
            this, &EventController::onRecoverySuccessful);
    connect(messageController, &MessageController::recoveryFailed,
            this, &EventController::onRecoveryFailed);
    connect(messageController, &MessageController::backupCodesRegenerated,
            this, &EventController::onBackupCodesRegenerated);
    connect(messageController, &MessageController::backupCodeRegenerationFailed,
            this, &EventController::onBackupCodeRegenerationFailed);
    connect(socketManager, &SocketManager::registrationComplete,
            this, &EventController::onRegisterSuccessful);
    connect(socketManager, &SocketManager::serverUnreachable,
            this, &EventController::onServerUnreachable);
    connect(messageController, &MessageController::messageEdited,
            this, &EventController::onMessageEdited);
    connect(messageController, &MessageController::messageDeleted,
            this, &EventController::onMessageDeleted);
    connect(messageController, &MessageController::olderMessagesReceived,
            this, &EventController::onOlderMessagesReceived);
    connect(messageController, &MessageController::userManagementActionResult,
            this, &EventController::onUserManagementActionResult);
    connect(messageController, &MessageController::forcedDisconnectReceived,
            this, &EventController::onForcedDisconnectReceived);
}

// ---------------------------------------------------------------------------------

void EventController::onLoginSuccessful(const User& user) {
    session_->setUser(user);
    session_->setCurrentChannelId(0);

    applyIdentityToUi(user);

    uiController->getMessageModel()->clear();
    ui->listMessages->viewport()->update();
    ui->inputMessage->setEnabled(false);
    ui->inputMessage->setPlaceholderText(
        QCoreApplication::translate("EventController", "placeholder.messageInputNoChannel.text")
    );
    uiController->showChatUI();

    qDebug() << "Login successful for user:" << user.username();
}

void EventController::applyIdentityToUi(const User& user) {
    // UiController and the message delegate each keep their own copy of who we
    // are: the delegate decides which messages are ours and which context-menu
    // entries to offer, UiController gates the administration UI. Both were
    // set once at login, so after a rename or a role change they went on
    // describing the person we used to be - own messages stopped being
    // recognised as own, and moderation entries lingered.
    auto* delegate = static_cast<UiMessageDelegate*>(
        ui->listMessages->itemDelegate());
    delegate->setCurrentUsername(user.username());
    delegate->setCurrentRole(user.role());

    uiController->setCurrentUsername(user.username());
    uiController->setCurrentRole(user.role());
    uiController->setCurrentUserId(user.userId());

    uiController->updateAdminMenu(user);

    // The delegate's copies are read while painting, and nothing about setting
    // them marks the view dirty, so already-visible messages would keep their
    // old alignment until something else forced a repaint.
    ui->listMessages->viewport()->update();
}

void EventController::onLoginFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.loginFailed.title"),
        error
    );
}

void EventController::onRegisterSuccessful(
    const User& user,
    const QString& accountId,
    const QStringList& backupCodes,
    const QStringList& mnemonic)
{
    Q_UNUSED(user)
    RegistrationSuccessDialog dialog(accountId, backupCodes, mnemonic, mainWindow);
    dialog.exec();
    uiController->showAuthUI();
}

void EventController::onBackupCodesRegenerated(const QStringList& backupCodes) {
    BackupCodesDialog dialog(backupCodes, mainWindow);
    dialog.exec();
}

void EventController::onBackupCodeRegenerationFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.backupCodeRegenFailed.title"),
        error
    );
}

void EventController::onRegisterFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.registerFailed.title"),
        error
    );
}

void EventController::onUpdateSuccessful(const User& user) {
    // The server sends back the record it actually stored. Dropping it left the
    // session holding the old username and avatar, so reopening Edit Profile
    // showed stale fields even though everyone else had already been told.
    session_->setUser(user);
    applyIdentityToUi(user);

    // Deferred by one turn of the event loop, and it has to be. This runs
    // inside SocketManager's readyRead handler, and QIODevice does not re-emit
    // readyRead while a slot connected to it has re-entered the event loop -
    // which a modal does. Opening one here stops the client reading the socket
    // at all until some unrelated packet arrives, so the roster that follows a
    // profile update sat unread until you switched channels and the history
    // response woke the socket up.
    QMetaObject::invokeMethod(this, [this] {
        prompts_->info(
            QCoreApplication::translate("EventController", "messageBox.userProfileUpdateSuccess.title"),
            QCoreApplication::translate("EventController", "messageBox.userProfileUpdateSuccess.body")
        );
    }, Qt::QueuedConnection);
}

void EventController::onUpdateFailed(const QString& error) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.userProfileUpdateFailed.title"),
        error
    );
}

void EventController::onLogoutReceived(const QString& message) {
    QString formatted = message.arg(session_->user().username());
    ui->txtSysMsg->append(formatted);
    uiController->showAuthUI();
}

void EventController::onServerUnreachable(const QString &message) {
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.serverUnreachable.title"),
        message
    );
}

void EventController::onChatMessageReceived(const Message& msg) {
    messageController->displayChatMessage(msg);
}

void EventController::onChannelHistoryReceived(
    const QString& channelId,
    const QVector<Message>& messages)
{
    if (channelId.toULongLong() != session_->currentChannelId()) {
        qDebug() << "Ignoring outdated history for channel" << channelId;
        return;
    }

    messageController->displayChatHistory(messages);
}

void EventController::onUserListUpdated(const QJsonObject& obj) {
    uiController->getUsersTreeModel()->updateFromJson(obj);
    uiController->getAdminUserModel()->updateFromJson(obj);
    applyOwnRoleFromUserList(obj);
}

void EventController::applyOwnRoleFromUserList(const QJsonObject& obj) {
    // The roster carries every user's current role, so a promotion or demotion
    // is already on its way to us - it just was not being read. Without this,
    // updateAdminMenu runs once at login and a demoted moderator keeps the
    // Administration menu until they reconnect. The server no longer honours
    // what that menu asks for, but a menu that only fails when clicked is its
    // own kind of broken.
    const qint64 ownUserId = session_->user().userId();
    if (ownUserId == 0) return;

    for (const QString& key : {QStringLiteral("activeUsers"), QStringLiteral("inactiveUsers")}) {
        for (const QJsonValue& v : obj[key].toArray()) {
            const QJsonObject entry = v.toObject();
            if (entry["userId"].toString().toLongLong() != ownUserId) continue;

            const QString role = entry["role"].toString();
            if (role.isEmpty() || role == session_->user().role()) return;

            User updated = session_->user();
            updated.setRole(role);
            session_->setUser(updated);
            applyIdentityToUi(updated);

            qDebug() << "Role changed to" << role << "- administration menu updated.";
            return;
        }
    }
}

void EventController::onSystemMessageReceived(const QString& msg) {
    if (msg == "DISCONNECTED") {
        uiController->showAuthUI();
    } else if (msg.startsWith("ERROR ")) {
        prompts_->warn(
            QCoreApplication::translate("EventController", "messageBox.error.title"),
            msg.mid(6)
        );
    } else {
        ui->txtSysMsg->append(msg);
    }
}

void EventController::onServerBroadcastReceived(const QString& msg) {
    ui->txtSrvBc->setText(msg);
}

void EventController::onChannelMappingsReceived(const QHash<QString, uint64_t>& mappings) {
    qDebug() << "EventController received channelMappings:" << mappings.size();

    if (!uiController->channelManagerDialog) {
        qWarning() << "No active channel manager dialog to apply mappings";
        return;
    }

    uiController->channelManagerDialog->applyServerIdMappings(mappings);
    uiController->channelManagerDialog->close();
    uiController->channelManagerDialog->deleteLater();
    uiController->channelManagerDialog = nullptr;
    uiController->getChannelModel()->layoutChanged();

    qDebug() << "Mappings applied to channel manager dialog.";
}

void EventController::onChannelsLoaded(const QJsonArray& channelsArray) {
    uiController->getChannelModel()->clear();

    for (const auto& catVal : channelsArray) {
        if (!catVal.isObject()) continue;
        const QJsonObject catObj = catVal.toObject();

        auto* catItem = new QStandardItem(catObj["name"].toString());
        catItem->setData(catObj["id"].toString(), PersistentIdRole);

        const QJsonArray chArray = catObj["channels"].toArray();
        for (const auto& chVal : chArray) {
            if (!chVal.isObject()) continue;
            const QJsonObject chObj = chVal.toObject();

            auto* chItem = new QStandardItem(chObj["name"].toString());
            chItem->setData(chObj["id"].toString(), PersistentIdRole);
            catItem->appendRow(chItem);
        }

        uiController->getChannelModel()->appendRow(catItem);
    }

    ui->channelTree->expandAll();

    // A reconnect re-sends the whole tree, so this is the first moment the
    // channel the user was reading exists again to be selected.
    if (channelToRestore_ != 0) {
        const quint64 wanted = channelToRestore_;
        channelToRestore_ = 0;
        selectChannelById(wanted);
    }
}

bool EventController::selectChannelById(quint64 channelId) {
    if (channelId == 0) return false;

    auto* model = uiController->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* channelItem = category->child(row);
            const QVariant idData = channelItem->data(PersistentIdRole);
            if (!idData.isValid()) continue;

            const QString idStr = idData.userType() == QMetaType::QString
                ? idData.toString() : QString::number(idData.toULongLong());
            if (idStr.toULongLong() != channelId) continue;

            ui->channelTree->setCurrentIndex(channelItem->index());
            return true;
        }
    }
    return false;
}

void EventController::onReconnecting(int attempt, int maxAttempts, int seconds) {
    // Only on the first attempt: later ones would read back zero, since the
    // failed re-login already reset it.
    if (attempt == 1 && session_->currentChannelId() != 0)
        channelToRestore_ = session_->currentChannelId();

    ui->txtSysMsg->append(
        QCoreApplication::translate("EventController", "label.reconnecting")
            .arg(seconds).arg(attempt).arg(maxAttempts)
    );
}

void EventController::onReconnected() {
    ui->txtSysMsg->append(
        QCoreApplication::translate("EventController", "label.reconnected")
    );
}

void EventController::onReconnectAbandoned() {
    channelToRestore_ = 0;
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.disconnected.title"),
        QCoreApplication::translate("EventController", "label.reconnectFailed")
    );
}

void EventController::onRecoverySuccessful() {
    socketManager->disconnectFromServer();
    prompts_->info(
        QCoreApplication::translate("EventController", "messageBox.recoverySuccess.title"),
        QCoreApplication::translate("EventController", "messageBox.recoverySuccess.body")
    );
}

void EventController::onRecoveryFailed(const QString& error) {
    socketManager->disconnectFromServer();
    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.recoveryFail.title"),
        error
    );
}

void EventController::onOlderMessagesReceived(
    const QString& channelId,
    const QVector<Message>& messages,
    bool hasMore)
{
    Q_UNUSED(hasMore)
    if (channelId.toULongLong() != session_->currentChannelId()) return;

    QList<Message> decrypted;
    for (const auto& msg: messages) {
        Message m = msg;
        if (!m.deleted()) {
            uint32_t key = messageController->getChannelKey(m.channelId());
            NCCrypt crypt(key);
            m.setContent(QString::fromStdString(crypt.msgDecrypt(m.content().toStdString())));
        }
        decrypted.append(m);
    }

    uiController->getMessageModel()->prependMessages(decrypted);
}

void EventController::onMessageEdited(
    const QString& messageId,
    const QString& newContent,
    const QString& channelId)
{
    Q_UNUSED(channelId)
    // Decrypt content before displaying
    uint32_t key = messageController->getChannelKey(channelId);
    NCCrypt crypt(key);
    QString plain = QString::fromStdString(crypt.msgDecrypt(newContent.toStdString()));
    uiController->getMessageModel()->editMessage(messageId, plain);
}

void EventController::onMessageDeleted(
    const QString& messageId,
    const QString& channelId,
    bool hard)
{
    Q_UNUSED(channelId)
    uiController->getMessageModel()->deleteMessage(messageId, hard);
}

void EventController::onUserManagementActionResult(bool success, const QString& action, const QString& userId, const QString& error) {
    Q_UNUSED(userId)
    Q_UNUSED(action)
    if (!success) {
        prompts_->warn(
            QCoreApplication::translate("EventController", "messageBox.userManagementFail.title"),
            error
        );
    }
}

void EventController::onForcedDisconnectReceived(const QString& reasonCode) {
    QString text;
    if (reasonCode == "KICKED_BY_ADMIN")
        text = QCoreApplication::translate("EventController", "messageBox.kickedMessage.text");
    else if (reasonCode == "BANNED_BY_ADMIN")
        text = QCoreApplication::translate("EventController", "messageBox.bannedMessage.text");
    else if (reasonCode == "ACCOUNT_DELETED")
        text = QCoreApplication::translate("EventController", "messageBox.accountDisabled.text");
    else
        text = reasonCode;

    prompts_->warn(
        QCoreApplication::translate("EventController", "messageBox.disconnected.title"),
        text
    );
}