#include "ComposerController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/controllers/UiController.h"
#include "src/controllers/ChannelController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/model/Message.h"
#include "src/utils/MessageMarkup.h"
#include "ui_mainwindow.h"

#include <QCoreApplication>
#include <QTextCursor>

using synapsys::model::Message;
namespace MessageMarkup = synapsys::utils::MessageMarkup;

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
    // Escape and the banner's close button end whichever mode is showing: an
    // edit throws its text away, a reply keeps what has been typed.
    auto endMode = [this] {
        if (isEditingMessage_) cancelMessageEdit();
        else                   cancelReply();
    };
    connect(ui_->inputMessage, &DynQTextEdit::escapePressed, this, endMode);
    connect(ui_->inputMessage, &DynQTextEdit::bannerDismissed, this, endMode);

    ui_->inputMessage->setMentionCandidateProvider([this] { return mentionCandidates(); });

    // The composer's height changes how much room the message list has, so
    // re-lay it out and keep the newest message in view.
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
    connect(delegate, &UiMessageDelegate::replyRequested,
            this, &ComposerController::beginReply);
    connect(delegate, &UiMessageDelegate::taskToggleRequested,
            this, &ComposerController::toggleTask);
    connect(uiController_, &UiController::replyMessageRequested,
            this, &ComposerController::beginReply);

    connect(uiController_, &UiController::editMessageRequested,
            this, &ComposerController::beginMessageEdit);
    connect(uiController_, &UiController::deleteMessageRequested,
            this, &ComposerController::confirmAndDeleteMessage);

    // Changing channel abandons an in-progress edit, the message being
    // edited isn't on screen any more.
    connect(channelController_, &ChannelController::composerResetRequested,
            this, &ComposerController::resetComposerMode);
}

bool ComposerController::inChannel() const {
    return session_->currentDmPeerId().isEmpty() && session_->currentChannelId() != 0;
}

QStringList ComposerController::mentionCandidates() const {
    if (!inChannel()) return {};

    QStringList names;
    UsersTreeModel* users = uiController_->getUsersTreeModel();
    for (int cat = 0; cat < users->rowCount(); ++cat) {
        QStandardItem* category = users->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            const QString name = category->child(row)->data(UsersTreeModel::UsernameRole).toString();
            if (!name.isEmpty()) names << name;
        }
    }
    names.removeDuplicates();

    if (MessageMarkup::mayMentionEveryone(session_->user().role()))
        names = QStringList{ QStringLiteral("everyone"), QStringLiteral("here") } + names;
    return names;
}

QString ComposerController::composeOutgoing(const QString& typed, const QString& replyRef, quint64 replyPing) const {
    // A DM is only ever between two people, so there is nobody to notify.
    if (!inChannel()) return MessageMarkup::withReply(replyRef, typed);

    QHash<QString, quint64> idByName;
    UsersTreeModel* users = uiController_->getUsersTreeModel();
    for (int cat = 0; cat < users->rowCount(); ++cat) {
        QStandardItem* category = users->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* u = category->child(row);
            const quint64 id = u->data(UsersTreeModel::UserIdRole).toString().toULongLong();
            if (id != 0) idByName.insert(u->data(UsersTreeModel::UsernameRole).toString().toLower(), id);
        }
    }

    const QString encoded = MessageMarkup::encodeMentions(typed, [&idByName](const QString& name) {
        return idByName.value(name.toLower(), 0);
    }, MessageMarkup::mayMentionEveryone(session_->user().role()));
    return MessageMarkup::withReply(replyRef, encoded, replyPing);
}

// --- Send and edit dispatch: is a DM peer selected, or are we in a channel? ---

void ComposerController::sendMessage() {
    if (!socketManager_->isConnected()) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.title"),
            QCoreApplication::translate("AppController", "messageBox.messageSendErrorNotConnected.body")
        );
        return;
    }

    const QString typed = ui_->inputMessage->toPlainText().trimmed();
    if (typed.isEmpty()) return;

    if (isEditingMessage_) {
        const QString content = composeOutgoing(typed, editingReplyRef_, editingReplyPing_);
        if (!session_->currentDmPeerId().isEmpty())
            dmMessageController_->sendDmMessageEdit(session_->currentDmPeerId(), editingMessageId_, content);
        else
            channelController_->sendMessageEdit(editingMessageId_, editingChannelId_, content);

        cancelMessageEdit();
        return;
    }

    const QString content = composeOutgoing(typed, replyingToId_,
        ui_->inputMessage->replyMentionEnabled() ? replyingToAuthor_ : 0);

    if (!session_->currentDmPeerId().isEmpty()) {
        dmMessageController_->sendDmMessage(session_->currentDmPeerId(), content);
        ui_->inputMessage->clear();
        cancelReply();
        return;
    }

    if (session_->currentChannelId() == 0) {
        prompts_->info(
            "No channel",
            "Please select a channel first."
        );
        return;
    }

    if (!channelController_->canEncryptFor(QString::number(session_->currentChannelId()))) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.channelKeyMissing.title"),
            QCoreApplication::translate("AppController", "messageBox.channelKeyMissing.body")
        );
        return;
    }

    socketManager_->sendMessage(
        Message(session_->user().username(), content, QString::number(session_->currentChannelId()))
    );

    ui_->inputMessage->clear();
    cancelReply();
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

// --- Edit state ---

void ComposerController::beginMessageEdit(const QModelIndex& index) {
    if (!index.isValid()) return;
    if (index.data(UiMessageModel::DeletedRole).toBool()) return;

    cancelReply();

    editingMessageId_ = index.data(UiMessageModel::MessageIdRole).toString();
    editingChannelId_ = QString::number(session_->currentChannelId());
    isEditingMessage_ = true;

    // Banner first: it changes the composer's viewport margins, so setting it
    // after loading the text would re-lay out content that's already in place.
    ui_->inputMessage->setEditingIndicatorVisible(true);

    // Edited as it was typed: mentions back to names, the reply header kept
    // aside and put back on when the edit is sent.
    const QString raw = index.data(UiMessageModel::ContentRole).toString();
    editingReplyRef_ = MessageMarkup::replyRef(raw);
    editingReplyPing_ = MessageMarkup::replyPing(raw);
    UiMessageModel* model = uiController_->getMessageModel();
    ui_->inputMessage->setPlainText(MessageMarkup::decodeMentions(MessageMarkup::body(raw),
        [model](quint64 id) { return model->nameForUserId(id); }));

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
    editingReplyRef_.clear();
    editingReplyPing_ = 0;

    ui_->inputMessage->clear();
    ui_->inputMessage->setEditingIndicatorVisible(false);
}

void ComposerController::beginReply(const QModelIndex& index) {
    if (!index.isValid() || index.data(UiMessageModel::DeletedRole).toBool()) return;
    const QString id = index.data(UiMessageModel::MessageIdRole).toString();
    if (id.isEmpty() || id.startsWith(QStringLiteral("divider-"))) return;
    if (!ui_->inputMessage->isEnabled()) return;

    if (isEditingMessage_) cancelMessageEdit();

    replyingToId_ = id;
    replyingToAuthor_ = index.data(UiMessageModel::UserIdRole).toULongLong();

    // Offered where it means something: in a channel, and not on your own message.
    const bool offerMention = inChannel() && replyingToAuthor_ != 0
        && replyingToAuthor_ != static_cast<quint64>(session_->user().userId());
    ui_->inputMessage->setReplyIndicator(index.data(UiMessageModel::UsernameRole).toString(), offerMention);
    ui_->inputMessage->setFocus();
}

void ComposerController::cancelReply() {
    if (replyingToId_.isEmpty()) return;
    replyingToId_.clear();
    replyingToAuthor_ = 0;
    ui_->inputMessage->setReplyIndicator(QString());
}

void ComposerController::toggleTask(const QModelIndex& index, int taskIndex) {
    if (!index.isValid() || index.data(UiMessageModel::DeletedRole).toBool()) return;
    if (!socketManager_->isConnected()) return;

    const QString raw = index.data(UiMessageModel::ContentRole).toString();
    const QString toggled = MessageMarkup::toggleTask(raw, taskIndex);
    if (toggled == raw) return;

    const QString messageId = index.data(UiMessageModel::MessageIdRole).toString();
    if (!session_->currentDmPeerId().isEmpty())
        dmMessageController_->sendDmMessageEdit(session_->currentDmPeerId(), messageId, toggled);
    else
        channelController_->sendMessageEdit(messageId, QString::number(session_->currentChannelId()), toggled);
}

void ComposerController::resetComposerMode() {
    cancelMessageEdit();
    cancelReply();
}

} // namespace synapsys::controller