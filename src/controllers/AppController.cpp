#include "AppController.h"

#include "src/session/ClientSession.h"
#include "src/ui/prompts/IUserPrompts.h"

#include "ui_mainwindow.h"
#include "src/ui/components/models/UiMessageModel.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QDebug>
#include <QTextCursor>

#include "src/ui/components/delegates/UiMessageDelegate.h"

using synapsys::controller::AppController;

AppController::AppController(
    Ui::MainWindow*    ui,
    UiController*      uiController,
    i18n::TranslationManager* translationManager,
    MessageController* messageController,
    SocketManager*     socketManager,
    session::ClientSession* session,
    ui::IUserPrompts*  prompts,
    QMainWindow*       mainWindow,
    QObject*           parent
)
    : QObject(parent),
      ui(ui),
      uiController(uiController),
      translationManager(translationManager),
      messageController(messageController),
      socketManager(socketManager),
      session_(session),
      prompts_(prompts),
      mainWindow(mainWindow)
{
    Q_ASSERT(session_);
    Q_ASSERT(prompts_);

    serverListController_ = new ServerListController(ui, socketManager, prompts_, mainWindow, this);
    authController_       = new AuthController(ui, messageController, socketManager, session_,
                                                serverListController_, prompts_, mainWindow, this);
    channelController_    = new ChannelController(ui, uiController, messageController, socketManager, session_, this);
    typingController_     = new TypingController(ui, messageController, socketManager, session_, this);

    dmIdentityController_ = new DmIdentityController(session_, messageController, socketManager, this);
    dmSessionController_  = new DmSessionController(session_, messageController, uiController, socketManager,
                                                      dmIdentityController_, prompts_, ui, this);
    dmMessageController_  = new DmMessageController(session_, messageController, uiController, socketManager, prompts_, this);
    dmConversationController_ = new DmConversationController(session_, messageController, uiController, ui, this);
}

// -----------------------------------------------------------------------------
// Signals
// -----------------------------------------------------------------------------
void AppController::connectSignals() {
    // --- Authentication & session lifecycle ---------------------------------
    connect(uiController, &UiController::loginButtonClicked,
            authController_, &AuthController::handleLogin);
    connect(uiController, &UiController::registerButtonClicked,
            authController_, &AuthController::openRegisterDialog);
    connect(uiController, &UiController::disconnectActionTriggered,
            this, &AppController::disconnectFromServer);
    connect(uiController, &UiController::editProfileActionTriggered,
            this, &AppController::onChangeProfileTriggered);

    // handleLogin() emits aboutToLogin() first thing — direct connection runs
    // this synchronously before handleLogin() continues, matching the
    // original "disconnectFromServer(); ...read fields..." ordering.
    connect(authController_, &AuthController::aboutToLogin,
            this, &AppController::disconnectFromServer, Qt::DirectConnection);
    connect(authController_, &AuthController::dmIdentityProvisioningNeeded,
            dmIdentityController_, &DmIdentityController::ensureDmIdentity);

    // --- Channels & messaging -------------------------------------------------
    connect(uiController, &UiController::emojiSelected,
            this, [this](const QString& glyph) {
                ui->inputMessage->insertEmoji(glyph);
            });
    connect(uiController, &UiController::requestUserManagementAction,
            this, &AppController::sendUserManagementAction);

    connect(ui->inputMessage, &DynQTextEdit::enterPressed,
            this, &AppController::sendMessage);
    connect(ui->inputMessage, &DynQTextEdit::geometryAdjusted,
            ui->listMessages, [=] {
                ui->listMessages->doItemsLayout();
                ui->listMessages->scrollToBottom();
            });
    if (auto* dyn = qobject_cast<DynQTextEdit*>(ui->inputMessage)) {
        connect(dyn, &DynQTextEdit::escapePressed,
                this, &AppController::cancelMessageEdit);
    }

    auto* delegate = static_cast<UiMessageDelegate*>(ui->listMessages->itemDelegate());
    connect(delegate, &UiMessageDelegate::editRequested,
        this, &AppController::beginMessageEdit);
    connect(delegate, &UiMessageDelegate::deleteRequested,
        this, &AppController::confirmAndDeleteMessage);

    connect(uiController, &UiController::editMessageRequested,
        this, &AppController::beginMessageEdit);
    connect(uiController, &UiController::deleteMessageRequested,
        this, &AppController::confirmAndDeleteMessage);

    // --- Channel controller wiring ------------------------------------------
    connect(channelController_, &ChannelController::composerResetRequested,
        this, &AppController::cancelMessageEdit);
    connect(channelController_, &ChannelController::typingResetRequested,
        typingController_, &TypingController::clearTypingIndicators);

    // --- Direct Messages: cross-controller wiring -------------------------------
    connect(uiController, &UiController::requestStartDm,
        dmSessionController_, &DmSessionController::requestStartDm);

    connect(dmSessionController_, &DmSessionController::conversationUpsertRequested,
        dmConversationController_, &DmConversationController::onConversationUpsertRequested);
    connect(dmSessionController_, &DmSessionController::conversationSessionStateChanged,
        dmConversationController_, &DmConversationController::onConversationSessionStateChanged);
    connect(dmSessionController_, &DmSessionController::conversationRemoved,
        dmConversationController_, &DmConversationController::onConversationRemoved);
    connect(dmSessionController_, &DmSessionController::conversationDismissed,
        dmConversationController_, &DmConversationController::onConversationDismissed);
    connect(dmSessionController_, &DmSessionController::conversationOpenRequested,
        this, &AppController::switchToDmConversation);
    connect(dmSessionController_, &DmSessionController::dmSessionEstablished,
        dmConversationController_, &DmConversationController::onDmSessionEstablished);

    connect(dmMessageController_, &DmMessageController::lastMessagePreviewChanged,
        dmConversationController_, &DmConversationController::onLastMessagePreviewChanged);
    connect(dmMessageController_, &DmMessageController::composerRefreshNeeded,
        dmConversationController_, &DmConversationController::onComposerRefreshNeeded);

    connect(dmConversationController_, &DmConversationController::needsChannelFallback,
        channelController_, &ChannelController::switchToFirstAvailableChannel);

    connect(ui->dmConversationsView, &DmConversationsView::conversationSelected,
        this, &AppController::switchToDmConversation);

    authController_->connectSignals();
    serverListController_->connectSignals();
    channelController_->connectSignals();
    typingController_->connectSignals();

    dmIdentityController_->connectSignals();
    dmSessionController_->connectSignals();
    dmMessageController_->connectSignals();
    dmConversationController_->connectSignals();

    serverListController_->populateServerList();
    authController_->tryAutoLogin();
}

// -----------------------------------------------------------------------------
// Messaging (composer dispatch — must branch between channel and DM)
// -----------------------------------------------------------------------------

void AppController::sendMessage() {
    if (!socketManager->isConnected()) {
        prompts_->warn(
                QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.title"),
                QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.body")
            );
        return;
    }

    const QString content = ui->inputMessage->toPlainText().trimmed();
    if (content.isEmpty()) return;

    if (isEditingMessage_) {
        if (!session_->currentDmPeerId().isEmpty()) {
            dmMessageController_->sendDmMessageEdit(session_->currentDmPeerId(), editingMessageId_, content);
        } else {
            channelController_->sendMessageEdit(editingMessageId_, editingChannelId_, content);
        }
        cancelMessageEdit();
        return;
    }

    if (!session_->currentDmPeerId().isEmpty()) {
        dmMessageController_->sendDmMessage(session_->currentDmPeerId(), content);
        ui->inputMessage->clear();
        return;
    }

    if (session_->currentChannelId() == 0) {
        prompts_->info(
            "No channel",
            "Please select a channel first."
        );
        return;
    }

    socketManager->sendMessage(
        Message(session_->user().username(), content, QString::number(session_->currentChannelId()))
    );

    ui->inputMessage->clear();
}

// -----------------------------------------------------------------------------
// Connection
// -----------------------------------------------------------------------------

void AppController::disconnectFromServer() {
    cancelMessageEdit();
    typingController_->resetAll();

    dmIdentityController_->clearLocalPrekeys();
    dmSessionController_->clearPendingRequests();
    dmConversationController_->model()->removeRows(0, dmConversationController_->model()->rowCount());

    socketManager->disconnectFromServer();
    uiController->getMessageModel()->clear();

    // Drops user, channel, DM peer, ephemeral caches/dividers, pending DM
    // modes, and scrubs the DM identity + storage password.
    session_->clear();

    uiController->showAuthUI();
}

// -----------------------------------------------------------------------------
// Profile
// -----------------------------------------------------------------------------

void AppController::onChangeProfileTriggered() {
    if (!editProfileDialog) {
        editProfileDialog = new EditProfileDialog(session_->user(), *socketManager, mainWindow);
        connect(editProfileDialog, &QDialog::destroyed, this, [this]() {
            editProfileDialog = nullptr;
        });
    }
    editProfileDialog->show();
    editProfileDialog->raise();
    editProfileDialog->activateWindow();
}

// -----------------------------------------------------------------------------
// Composer edit state (shared between channel and DM edit paths)
// -----------------------------------------------------------------------------

void AppController::beginMessageEdit(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;

    editingMessageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    editingChannelId_ = QString::number(session_->currentChannelId());
    isEditingMessage_ = true;

    auto* dyn = qobject_cast<DynQTextEdit*>(ui->inputMessage);
    if (dyn)
        dyn->setEditingIndicatorVisible(true);   // moved up: banner state set before content loads

    ui->inputMessage->setPlainText(index.data(UiMessageModel::ContentRole).toString());

    QTextCursor cursor = ui->inputMessage->textCursor();
    cursor.movePosition(QTextCursor::End);
    ui->inputMessage->setTextCursor(cursor);
    ui->inputMessage->setFocus();
}

void AppController::cancelMessageEdit() {
    if (!isEditingMessage_) return;
    isEditingMessage_ = false;
    editingMessageId_.clear();
    editingChannelId_.clear();
    ui->inputMessage->clear();

    if (auto* dyn = qobject_cast<DynQTextEdit*>(ui->inputMessage))
        dyn->setEditingIndicatorVisible(false);
}

void AppController::sendUserManagementAction(const QString &action, const QString &userId) {
    socketManager->sendUserManagementAction(action, userId);
}

void AppController::confirmAndDeleteMessage(const QModelIndex& index) {
    QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    if (!prompts_->confirm(
            QCoreApplication::translate("AppController", "messageBox.deleteMessage.title"),
            QCoreApplication::translate("AppController", "messageBox.deleteMessage.body"))) {
        return;
    }

    if (!session_->currentDmPeerId().isEmpty())
        dmMessageController_->sendDmMessageDelete(session_->currentDmPeerId(), messageId);
    else
        channelController_->sendMessageDelete(messageId, QString::number(session_->currentChannelId()));
}

// -----------------------------------------------------------------------------
// DM conversation switch wrapper (cross-cutting: cancels edit + typing first)
// -----------------------------------------------------------------------------

void AppController::switchToDmConversation(const QString& peerUserId) {
    cancelMessageEdit();
    typingController_->clearTypingIndicators();
    dmConversationController_->switchToDmConversation(peerUserId);
}