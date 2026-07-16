#include "AppController.h"
#include "ui_mainwindow.h"
#include "../utils/AuthUtils.h"
#include "../ui/components/dialogs/RegisterDialog.h"
#include "../ui/components/dialogs/RecoveryDialog.h"
#include "../ui/components/UiMessageModel.h"
#include "../ui/components/dialogs/ChannelManagerDialog.h"
#include <QMessageBox>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QInputDialog>
#include <QScrollBar>

#include "UiMessageDelegate.h"
#include "../utils/NCCrypt.h"


using nerv::controller::AppController;

AppController::AppController(
    Ui::MainWindow*    ui,
    UiController*      uiController,
    MessageController* messageController,
    SocketManager*     socketManager,
    ConfigController&  configControl,
    QMainWindow*       mainWindow,
    QObject*           parent
)
    : QObject(parent),
      ui(ui),
      uiController(uiController),
      messageController(messageController),
      socketManager(socketManager),
      configControl(configControl),
      mainWindow(mainWindow)
{}

// -----------------------------------------------------------------------------
// Signals
// -----------------------------------------------------------------------------
void AppController::connectSignals() {
    connect(uiController, &UiController::loginButtonClicked,
            this, &AppController::handleLogin);
    connect(uiController, &UiController::registerButtonClicked,
            this, &AppController::openRegisterDialog);
    connect(uiController, &UiController::disconnectActionTriggered,
            this, &AppController::disconnectFromServer);
    connect(uiController, &UiController::editConnectionActionTriggered,
            this, &AppController::onEditConnectionTriggered);
    connect(uiController, &UiController::editProfileActionTriggered,
            this, &AppController::onChangeProfileTriggered);
    connect(uiController, &UiController::requestChannelUpdate,
            this, &AppController::handleChannelsUpdate);
    connect(uiController, &UiController::emojiSelected,
            this, [this](const QString& glyph) {
                ui->inputMessage->insertPlainText(glyph);
            });

    connect(ui->btnRecover, &QPushButton::clicked,
            this, &AppController::openRecoveryDialog);
    connect(ui->inputMessage, &DynQTextEdit::enterPressed,
            this, &AppController::sendMessage);
    connect(ui->inputMessage, &DynQTextEdit::geometryAdjusted,
            ui->listMessages, [=] {
                ui->listMessages->doItemsLayout();
                ui->listMessages->scrollToBottom();
            });
    connect(ui->channelTree->selectionModel(),
            &QItemSelectionModel::currentChanged,
            this, &AppController::onChannelSelected);

    connect(ui->listMessages->verticalScrollBar(), &QScrollBar::valueChanged,
    this, [this](int value) {
        if (value == ui->listMessages->verticalScrollBar()->minimum()) {
            this->requestMoreMessages();
        }
    });

    auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());

    connect(delegate, &UiMessageDelegate::editRequested,
    this, [this](const QModelIndex& index) {
        // Show inline edit dialog
        QString currentContent = index.data(UiMessageModel::ContentRole).toString();
        QString messageId      = index.data(UiMessageModel::MessageIdRole).toString();
        QString channelId      = QString::number(this->currentChannelId());

        QInputDialog dialog(mainWindow);
        dialog.setWindowTitle(QCoreApplication::translate("AppController", "label.editMessageTitle"));
        dialog.setLabelText(QCoreApplication::translate("AppController", "label.editContentLabel"));
        dialog.setTextValue(currentContent);
        dialog.setOption(QInputDialog::UsePlainTextEditForTextInput, true);

        dialog.setMinimumWidth(400);
        dialog.setMinimumHeight(160);

        if (dialog.exec() == QDialog::Accepted) {
            QString newContent = dialog.textValue().trimmed();
            if (!newContent.isEmpty()) {
                this->sendMessageEdit(messageId, channelId, newContent);
            }
        }
    });

    connect(delegate, &UiMessageDelegate::deleteRequested,
    this, [this](const QModelIndex& index) {
        QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
        QString channelId = QString::number(this->currentChannelId());
        auto reply = QMessageBox::question(
            mainWindow,
            QCoreApplication::translate("AppController", "label.deleteMessageTitle"),
            QCoreApplication::translate("AppController", "errorMsg.deleteConfirm")
        );
        if (reply == QMessageBox::Yes)
            this->sendMessageDelete(messageId, channelId);
    });

    connect(uiController, &UiController::editMessageRequested,
    this, [this](const QModelIndex& index) {
        QString currentContent = index.data(UiMessageModel::ContentRole).toString();
        QString messageId      = index.data(UiMessageModel::MessageIdRole).toString();
        QString channelId      = QString::number(this->currentChannelId());
        bool ok = false;
        QString newContent = QInputDialog::getMultiLineText(
            mainWindow,
            QCoreApplication::translate("AppController", "label.editMessageTitle"),
            QCoreApplication::translate("AppController", "label.editContentLabel"),
            currentContent, &ok
        );
        if (ok && !newContent.trimmed().isEmpty())
            this->sendMessageEdit(messageId, channelId, newContent.trimmed());
    });

    connect(uiController, &UiController::deleteMessageRequested,
    this, [this](const QModelIndex& index) {
        QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
        QString channelId = QString::number(this->currentChannelId());
        auto reply = QMessageBox::question(
            mainWindow,
            QCoreApplication::translate("AppController", "label.deleteMessageTitle"),
            QCoreApplication::translate("AppController", "errorMsg.deleteConfirm")
        );
        if (reply == QMessageBox::Yes)
            this->sendMessageDelete(messageId, channelId);
    });
}

// -----------------------------------------------------------------------------
// Authentication
// -----------------------------------------------------------------------------

void AppController::handleLogin() {
    disconnectFromServer();

    const QString username = ui->inputUname->text().trimmed();
    const QString password = ui->inputPass->text();

    if (username.isEmpty() || password.isEmpty()) {
        QMessageBox::warning(mainWindow,
            QObject::tr("label.messageLoginTitle"),
            QObject::tr("label.messageLoginBody"));
        return;
    }

    socketManager->connectAndAuthenticate(
        nerv::network::PostHandshakeAction::Login,
        username,
        QString::fromStdString(hashPassword(password.toStdString()))
    );
}

void AppController::handleRegister(const QString& username, const QString& password) {
    if (username.isEmpty() || password.isEmpty()) {
        QMessageBox::warning(mainWindow, "Register",
            "Please enter username and password.");
        return;
    }
    socketManager->connectAndAuthenticate(
        nerv::network::PostHandshakeAction::Register, username, password
    );
}

void AppController::openRegisterDialog() {
    RegisterDialog dialog(mainWindow);
    if (dialog.exec() == QDialog::Accepted)
        handleRegister(dialog.getUsername(), dialog.getPassword());
}

// -----------------------------------------------------------------------------
// Messaging
// -----------------------------------------------------------------------------

void AppController::sendMessage() {
    if (!socketManager->isConnected()) {
        QMessageBox::warning(mainWindow,
            QObject::tr("label.connectionMessageTitle"),
            "label.connectionMessageBody");
        return;
    }
    if (currentChannelId_ == 0) {
        QMessageBox::information(mainWindow,
            "No channel", "Please select a channel first.");
        return;
    }

    const QString content = ui->inputMessage->toMarkdown().trimmed();
    if (content.isEmpty()) return;

    socketManager->sendMessage(
        Message(currentUser_.username(), content, QString::number(currentChannelId_))
    );
    ui->inputMessage->clear();
}

// -----------------------------------------------------------------------------
// Connection
// -----------------------------------------------------------------------------

void AppController::disconnectFromServer() {
    socketManager->disconnectFromServer();
    uiController->getMessageModel()->clear();
    currentUser_      = User();
    currentChannelId_ = 0;
    uiController->showAuthUI();
}

// -----------------------------------------------------------------------------
// Recovery
// -----------------------------------------------------------------------------

void AppController::openRecoveryDialog() {
    RecoveryDialog dialog(mainWindow);

    connect(&dialog, &RecoveryDialog::backupCodeRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& code,
                     const QString& newHash) {
            socketManager->sendBackupCodeRecovery(accountId, code, newHash);
        });

    connect(&dialog, &RecoveryDialog::seedPhraseRecoveryRequested,
        this, [this](const QString& accountId,
                     const QString& username,
                     const QStringList& phrase,
                     const QString& newHash) {
            socketManager->sendSeedPhraseRecoveryRequest(
                accountId, username, phrase, newHash);
        });

    dialog.exec();
}

// -----------------------------------------------------------------------------
// Channel selection
// -----------------------------------------------------------------------------

void AppController::onChannelSelected(
    const QModelIndex& current,
    const QModelIndex& previous)
{
    Q_UNUSED(previous)

    if (!current.isValid() || !current.parent().isValid()) {
        resetToNoChannelState();
        return;
    }

    auto* item = uiController->getChannelModel()->itemFromIndex(current);
    if (!item) { resetToNoChannelState(); return; }

    const QVariant idData = item->data(PersistentIdRole);
    if (!idData.isValid()) { resetToNoChannelState(); return; }

    QString idStr;
    if (idData.userType() == QMetaType::QString)
        idStr = idData.toString();
    else if (idData.canConvert<qlonglong>())
        idStr = QString::number(idData.toULongLong());

    if (idStr.isEmpty() || idStr.startsWith("temp-")) {
        resetToNoChannelState();
        return;
    }

    const uint64_t newId = idStr.toULongLong();
    if (newId == 0 || newId == currentChannelId_) return;

    currentChannelId_ = newId;
    ui->inputMessage->setEnabled(true);
    ui->inputMessage->setPlaceholderText(QCoreApplication::translate("MainWindow", "label.typeMessagePlaceholder"));
    messageController->setCurrentChannelId(QString::number(currentChannelId_));
    uiController->getMessageModel()->clear();
    loadMessagesForChannel(newId);
}

// -----------------------------------------------------------------------------
// Channel updates
// -----------------------------------------------------------------------------

void AppController::handleChannelsUpdate(const QByteArray& payload) {
    if (payload.isEmpty()) {
        qDebug() << "[Channel] Empty payload — skipping send";
        return;
    }
    socketManager->sendSecureRequest(MAGIC_CHANNEL_UPDATE, payload, LAYER_AEAD);
}

// -----------------------------------------------------------------------------
// Profile
// -----------------------------------------------------------------------------

void AppController::onChangeProfileTriggered() {
    if (!editProfileDialog) {
        editProfileDialog = new EditProfileDialog(currentUser_, *socketManager, mainWindow);
        connect(editProfileDialog, &QDialog::destroyed, this, [this]() {
            editProfileDialog = nullptr;
        });
    }
    editProfileDialog->show();
    editProfileDialog->raise();
    editProfileDialog->activateWindow();
}

void AppController::onEditConnectionTriggered() {
    configControl.editConnection(mainWindow);
}

void AppController::sendMessageEdit(
    const QString& messageId,
    const QString& channelId,
    const QString& newContent)
{
    if (!socketManager->isConnected()) return;

    // Re-encrypt with NCCrypt before sending
    uint32_t key = messageController->getChannelKey(channelId);
    NCCrypt crypt(key);
    QString encrypted = QString::fromStdString(crypt.msgEncrypt(newContent.toStdString()));

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;
    obj["content"]   = encrypted;

    socketManager->sendSecureRequest(
        MAGIC_MSG_EDIT,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void AppController::sendMessageDelete(
    const QString& messageId,
    const QString& channelId)
{
    if (!socketManager->isConnected()) return;

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;

    socketManager->sendSecureRequest(
        MAGIC_MSG_DELETE,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void AppController::requestMoreMessages() {
    if (!socketManager->isConnected() || currentChannelId_ == 0) return;

    QString oldest = uiController->getMessageModel()->oldestMessageId();
    if (oldest.isEmpty()) return;

    QJsonObject req;
    req["channelId"] = QString::number(currentChannelId_);
    req["before"]    = oldest;
    req["limit"]     = 50;

    socketManager->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact)
    );
}

// -----------------------------------------------------------------------------
// Private helpers
// -----------------------------------------------------------------------------

void AppController::loadMessagesForChannel(uint64_t channelId) {
    if (!socketManager->isConnected()) return;

    QJsonObject req;
    req["channelId"] = QString::number(channelId);
    socketManager->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact),
        LAYER_AEAD
    );
}

void AppController::resetToNoChannelState() {
    currentChannelId_ = 0;
    uiController->getMessageModel()->clear();
    ui->listMessages->viewport()->update();
    ui->inputMessage->setEnabled(false);
    ui->inputMessage->setPlaceholderText(QCoreApplication::translate("MainWindow", "label.chatInputPlaceholder"));
}