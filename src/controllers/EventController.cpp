#include "EventController.h"
#include "ui_mainwindow.h"
#include "../network/NetworkUtils.h"
#include "../ui/components/dialogs/RegistrationSuccessDialog.h"
#include "../model/qt/UiMessageModel.h"
#include <QMessageBox>
#include <QDebug>
#include <QStandardItem>

#include "UiMessageDelegate.h"
#include "../utils/NCCrypt.h"


using nerv::controller::EventController;

EventController::EventController(
    Ui::MainWindow* ui,
    UiController* uiController,
    MessageController* messageController,
    SocketManager* socketManager,
    AppController* appController,
    QMainWindow* mainWindow,
    QObject* parent
) :
    QObject(parent),
    ui(ui),
    uiController(uiController),
    messageController(messageController),
    socketManager(socketManager),
    appController(appController),
    mainWindow(mainWindow)
{};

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
    connect(messageController, &MessageController::systemMessageReceived,
            this, &EventController::onSystemMessageReceived);
    connect(messageController, &MessageController::channelMappingsReceived,
            this, &EventController::onChannelMappingsReceived);
    connect(messageController, &MessageController::channelsLoaded,
            this, &EventController::onChannelsLoaded);
    connect(messageController, &MessageController::recoverySuccessful,
            this, &EventController::onRecoverySuccessful);
    connect(messageController, &MessageController::recoveryFailed,
            this, &EventController::onRecoveryFailed);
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
    appController->currentUser() = user;
    appController->currentChannelId() = 0;

    // Pass username and role to delegate and context menu
    auto* delegate = static_cast<UiMessageDelegate*>(
        ui->listMessages->itemDelegate());
    delegate->setCurrentUsername(user.username());
    delegate->setCurrentRole(user.role());
    uiController->setCurrentUsername(user.username());
    uiController->setCurrentRole(user.role());
    uiController->setCurrentUserId(user.userId());

    uiController->getMessageModel()->clear();
    ui->listMessages->viewport()->update();
    ui->inputMessage->setEnabled(false);
    ui->inputMessage->setPlaceholderText(QCoreApplication::translate("MainWindow", "label.chatInputPlaceholder"));
    uiController->showChatUI();
    uiController->updateAdminMenu(user);

    qDebug() << "Login successful for user:" << user.username();
}

void EventController::onLoginFailed(const QString& error) {
    QMessageBox::warning(mainWindow, QObject::tr("label.messageLoginFailTitle"), error);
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

void EventController::onRegisterFailed(const QString& error) {
    QMessageBox::warning(mainWindow, QCoreApplication::translate("MainWindow", "label.messageRegisterFailTitle"), error);
}

void EventController::onUpdateSuccessful(const User& user) {
    Q_UNUSED(user)
    QMessageBox::information(mainWindow,
        QCoreApplication::translate("MainWindow", "label.messageUpdateSuccessTitle"),
        QCoreApplication::translate("MainWindow", "label.messageUpdateSuccessBody"));
}

void EventController::onUpdateFailed(const QString& error) {
    QMessageBox::warning(mainWindow, QCoreApplication::translate("MainWindow", "label.messageUpdateFailTitle"), error);
}

void EventController::onLogoutReceived(const QString& message) {
    ui->txtSysMsg->append(message);
    uiController->showAuthUI();
    /*
    QMessageBox msgBox(mainWindow);
    msgBox.setWindowTitle(QCoreApplication::translate("MainWindow", "label.logoutReceivedTitle"));
    msgBox.setText(message);
    msgBox.setIcon(QMessageBox::Information);
    msgBox.setStandardButtons(QMessageBox::Ok);
    msgBox.exec();
    */
}

void EventController::onServerUnreachable(const QString &message) {
    QMessageBox::warning(mainWindow, QCoreApplication::translate("MainWindow", "label.messageServerUnreachable"), message);
}

void EventController::onChatMessageReceived(const Message& msg) {
    NetworkUtils::processChatMessage(
        msg.toJson(),
        uiController->getMessageModel(),
        ui->listMessages,
        messageController
    );
}

void EventController::onChannelHistoryReceived(
    const QString& channelId,
    const QVector<Message>& messages)
{
    if (channelId.toULongLong() != appController->currentChannelId()) {
        qDebug() << "Ignoring outdated history for channel" << channelId;
        return;
    }

    uiController->getMessageModel()->clear();
    for (const auto& msg : messages) {
        NetworkUtils::processChatMessage(
            msg.toJson(),
            uiController->getMessageModel(),
            ui->listMessages,
            messageController
        );
    }
    ui->listMessages->scrollToBottom();
}

void EventController::onUserListUpdated(const QJsonObject& obj) {
    NetworkUtils::updateUserLists(
        uiController->getActiveUsersItem(),
        uiController->getOfflineUsersItem(),
        obj
    );
    ui->usrTreeView->expandAll();
    uiController->getAdminUserModel()->updateFromJson(obj);
}

void EventController::onSystemMessageReceived(const QString& msg) {
    if (msg == "DISCONNECTED") {
        uiController->showAuthUI();
    } else if (msg.startsWith("ERROR ")) {
        QMessageBox::warning(mainWindow, QCoreApplication::translate("MainWindow", "label.errorTitle"), msg.mid(6));
    } else {
        ui->txtSysMsg->append(msg);
    }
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
}

void EventController::onRecoverySuccessful() {
    socketManager->disconnectFromServer();
    QMessageBox::information(mainWindow,
        QCoreApplication::translate("MainWindow", "label.recoverySuccessfulTitle"),
        QCoreApplication::translate("MainWindow", "label.recoverySuccessfulBody"));
}

void EventController::onRecoveryFailed(const QString& error) {
    socketManager->disconnectFromServer();
    QMessageBox::warning(mainWindow, QCoreApplication::translate("MainWindow", "label.recoveryFailedTitle"), error);
}

void EventController::onOlderMessagesReceived(
    const QString& channelId,
    const QVector<Message>& messages,
    bool hasMore)
{
    Q_UNUSED(hasMore)
    if (channelId.toULongLong() != appController->currentChannelId()) return;

    QList<Message> decrypted;
    for (const auto& msg: messages) {
        Message m = Message::fromJson(msg.toJson());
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
        QMessageBox::warning(mainWindow,
            QCoreApplication::translate("MainWindow", "label.userMgmtFailedTitle"), error);
        return;
    }
}

void EventController::onForcedDisconnectReceived(const QString& reasonCode) {
    QString text;
    if (reasonCode == "KICKED_BY_ADMIN")
        text = QCoreApplication::translate("MainWindow", "label.kickedMessage");
    else if (reasonCode == "BANNED_BY_ADMIN")
        text = QCoreApplication::translate("MainWindow", "label.bannedMessage");
    else if (reasonCode == "ACCOUNT_DELETED")
        text = QCoreApplication::translate("MainWindow", "label.accountDeletedMessage");
    else
        text = reasonCode;

    QMessageBox::warning(mainWindow, QCoreApplication::translate("MainWindow", "label.disconnectedTitle"), text);
    // No showAuthUI() here — the socket's disconnected() handler fires
    // MAGIC_LOGOUT right after this and drives the UI transition on its own.
}