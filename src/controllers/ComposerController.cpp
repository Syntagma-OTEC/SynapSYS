#include "ComposerController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/controllers/UiController.h"
#include "src/controllers/ChannelController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/model/Message.h"
#include "ui_mainwindow.h"

#include <QCoreApplication>
#include <QTextCursor>

using synapsys::model::Message;

namespace synapsys::controller {

ComposerController::ComposerController(
    Ui::MainWindow*         ui,
    UiController*           uiController,
    network::SocketManager* socketManager,
    session::ClientSession* session,
    ui::IUserPrompts*       prompts,
    ChannelController*      channelController,
    DmMessageController*    dmMessageController,
    QObject*                parent
)
    : QObject(parent),
      ui_(ui),
      uiController_(uiController),
      socketManager_(socketManager),
      session_(session),
      prompts_(prompts),
      channelController_(channelController),
      dmMessageController_(dmMessageController)
{
    Q_ASSERT(ui_);
    Q_ASSERT(uiController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);
    Q_ASSERT(prompts_);
    Q_ASSERT(channelController_);
    Q_ASSERT(dmMessageController_);
}

void ComposerController::connectSignals() {
    // inputMessage is promoted to DynQTextEdit in mainwindow.ui, so these
    // signals are reachable without a cast.
    connect(ui_->inputMessage, &DynQTextEdit::enterPressed,
            this, &ComposerController::sendMessage);
    connect(ui_->inputMessage, &DynQTextEdit::escapePressed,
            this, &ComposerController::cancelMessageEdit);

    // The composer grows and shrinks with its content, which changes how much
    // room the message list has — re-lay it out and keep the newest message
    // in view. Scoped to listMessages so the connection dies with the view.
    connect(ui_->inputMessage, &DynQTextEdit::geometryAdjusted,
            ui_->listMessages, [this] {
                ui_->listMessages->doItemsLayout();
                ui_->listMessages->scrollToBottom();
            });

    connect(uiController_, &UiController::emojiSelected,
            this, [this](const QString& glyph) {
                ui_->inputMessage->insertEmoji(glyph);
            });

    // Edit/delete arrive from two places: the hover buttons the delegate
    // paints, and the list's context menu (via UiController).
    auto* delegate = static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate());
    connect(delegate, &UiMessageDelegate::editRequested,
            this, &ComposerController::beginMessageEdit);
    connect(delegate, &UiMessageDelegate::deleteRequested,
            this, &ComposerController::confirmAndDeleteMessage);

    connect(uiController_, &UiController::editMessageRequested,
            this, &ComposerController::beginMessageEdit);
    connect(uiController_, &UiController::deleteMessageRequested,
            this, &ComposerController::confirmAndDeleteMessage);

    // Changing channel abandons an in-progress edit — the message being
    // edited isn't on screen any more.
    connect(channelController_, &ChannelController::composerResetRequested,
            this, &ComposerController::cancelMessageEdit);
}

// -----------------------------------------------------------------------------
// Send / edit dispatch — the one question this class exists to answer:
// is a DM peer selected, or are we in a channel?
// -----------------------------------------------------------------------------

void ComposerController::sendMessage() {
    if (!socketManager_->isConnected()) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.title"),
            QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.body")
        );
        return;
    }

    const QString content = ui_->inputMessage->toPlainText().trimmed();
    if (content.isEmpty()) return;

    if (isEditingMessage_) {
        if (!session_->currentDmPeerId().isEmpty())
            dmMessageController_->sendDmMessageEdit(session_->currentDmPeerId(), editingMessageId_, content);
        else
            channelController_->sendMessageEdit(editingMessageId_, editingChannelId_, content);

        cancelMessageEdit();
        return;
    }

    if (!session_->currentDmPeerId().isEmpty()) {
        dmMessageController_->sendDmMessage(session_->currentDmPeerId(), content);
        ui_->inputMessage->clear();
        return;
    }

    if (session_->currentChannelId() == 0) {
        prompts_->info(
            "No channel",
            "Please select a channel first."
        );
        return;
    }

    socketManager_->sendMessage(
        Message(session_->user().username(), content, QString::number(session_->currentChannelId()))
    );

    ui_->inputMessage->clear();
}

void ComposerController::confirmAndDeleteMessage(const QModelIndex& index) {
    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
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
// Edit state
// -----------------------------------------------------------------------------

void ComposerController::beginMessageEdit(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;

    editingMessageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    editingChannelId_ = QString::number(session_->currentChannelId());
    isEditingMessage_ = true;

    // Banner first: it changes the composer's viewport margins, so setting it
    // after loading the text would re-lay out content that's already in place.
    ui_->inputMessage->setEditingIndicatorVisible(true);

    ui_->inputMessage->setPlainText(index.data(UiMessageModel::ContentRole).toString());

    QTextCursor cursor = ui_->inputMessage->textCursor();
    cursor.movePosition(QTextCursor::End);
    ui_->inputMessage->setTextCursor(cursor);
    ui_->inputMessage->setFocus();
}

void ComposerController::cancelMessageEdit() {
    if (!isEditingMessage_) return;

    isEditingMessage_ = false;
    editingMessageId_.clear();
    editingChannelId_.clear();

    ui_->inputMessage->clear();
    ui_->inputMessage->setEditingIndicatorVisible(false);
}

} // namespace synapsys::controller