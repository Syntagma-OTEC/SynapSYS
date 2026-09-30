#include "ComposerController.h"
#include "ComposerAttachments.h"
#include "src/network/GifFavorites.h"
#include "src/network/GifService.h"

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
#include "src/utils/AvatarCache.h"
#include <QStandardItemModel>
#include "ui_mainwindow.h"

#include <QCoreApplication>
#include <QFileDialog>
#include <QSettings>
#include <QStandardPaths>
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
    network::AttachmentTransfer* attachmentTransfer,
    network::GifService*    gifService,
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
    attachments_ = new ComposerAttachments(ui_->inputMessage, attachmentTransfer, prompts_, this);
    gifs_ = gifService;
    gifSend_ = new ComposerAttachments(nullptr, attachmentTransfer, prompts_, this);
}

void ComposerController::retryAttachments() {
    attachments_->retryDisconnected();
}

void ComposerController::pickAttachments() {
    // Remembered, the way a file picker is expected to remember.
    QSettings settings;
    const QString start = settings.value(QStringLiteral("composer/attachDir"),
        QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).toString();
    const QStringList paths = QFileDialog::getOpenFileNames(ui_->inputMessage->window(),
        QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.title"), start,
        QCoreApplication::translate("ComposerAttachments", "dialog.attachImage.filter")
            + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.gif)"));
    if (paths.isEmpty()) return;
    settings.setValue(QStringLiteral("composer/attachDir"), QFileInfo(paths.first()).absolutePath());
    attachments_->addFiles(paths, session_->currentDmPeerId());
    ui_->inputMessage->setFocus();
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
    // Channels can be linked from a DM as well: both people are on this server.
    ui_->inputMessage->setChannelCandidateProvider([this] {
        QStringList names;
        QStandardItemModel* channels = uiController_->getChannelModel();
        for (int cat = 0; cat < channels->rowCount(); ++cat)
            for (int row = 0; row < channels->item(cat)->rowCount(); ++row)
                names << channels->item(cat)->child(row)->text();
        names.removeDuplicates();
        return names;
    });
    ui_->inputMessage->setMentionAvatarProvider([this](const QString& name) {
        UsersTreeModel* users = uiController_->getUsersTreeModel();
        for (int cat = 0; cat < users->rowCount(); ++cat) {
            QStandardItem* category = users->item(cat);
            for (int row = 0; row < category->rowCount(); ++row) {
                QStandardItem* u = category->child(row);
                if (u->data(UsersTreeModel::UsernameRole).toString() != name) continue;
                const QString avatar = u->data(UsersTreeModel::AvatarBase64Role).toString();
                return avatar.isEmpty() ? QPixmap() : AvatarCache::instance().get(name, avatar, 20);
            }
        }
        return QPixmap();
    });

    // The composer's height changes how much room the message list has, so
    // re-lay it out and keep the newest message in view.
    connect(ui_->inputMessage, &DynQTextEdit::geometryAdjusted,
            ui_->listMessages, [this] {
                ui_->listMessages->doItemsLayout();
                ui_->listMessages->scrollToBottom();
            });

    connect(ui_->inputMessage, &DynQTextEdit::attachButtonClicked, this, &ComposerController::pickAttachments);
    connect(ui_->inputMessage, &DynQTextEdit::filesOffered, this, [this](const QStringList& paths) {
        attachments_->addFiles(paths, session_->currentDmPeerId());
    });
    connect(ui_->inputMessage, &DynQTextEdit::imageDataOffered, this, [this](const QByteArray& bytes, const QString& name) {
        attachments_->addData(bytes, name, session_->currentDmPeerId());
    });
    connect(ui_->inputMessage, &DynQTextEdit::gifButtonClicked, this, &ComposerController::openGifPicker);
    connect(gifSend_, &ComposerAttachments::allUploaded, this, &ComposerController::sendQueuedGifs);
    connect(gifSend_, &ComposerAttachments::uploadFailed, this, [this](const QString& error) {
        gifSend_->clear();
        prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.title"), error);
    });
    connect(gifs_, &network::GifService::fullReady, this, [this](const QString& id, const QByteArray& file) {
        const auto it = gifsToSend_.constFind(id);
        if (it == gifsToSend_.constEnd()) return;
        const QString name = it.value();
        gifsToSend_.remove(id);
        gifSend_->addData(file, name, session_->currentDmPeerId());
    });
    connect(gifs_, &network::GifService::fullFailed, this, [this](const QString& id, const QString&) {
        if (!gifsToSend_.remove(id)) return;
        prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.title"),
                       QCoreApplication::translate("ComposerAttachments", "messageBox.gifNotSent.body"));
    });

    // Return pressed while the images were still going up: sent once they are.
    connect(attachments_, &ComposerAttachments::allUploaded, this, [this] {
        if (sendWhenReady_) sendMessage();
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

    for (const auto& [name, id] : mentionableRoles()) {
        Q_UNUSED(id)
        if (!names.contains(name, Qt::CaseInsensitive)) names << name;
    }

    if (session_->canIn(session_->currentChannelId(), synapsys::model::MentionEveryone))
        names = QStringList{ QStringLiteral("everyone"), QStringLiteral("here") } + names;
    return names;
}

QVector<QPair<QString, quint64>> ComposerController::mentionableRoles() const {
    QVector<QPair<QString, quint64>> out;
    if (!inChannel()) return out;
    const bool any = session_->canIn(session_->currentChannelId(), synapsys::model::MentionEveryone);
    for (const synapsys::model::RoleDef& r : session_->roles()) {
        if (r.isEveryone()) continue;
        if (r.mentionable || any) out.append({ r.name, r.id });
    }
    return out;
}

QString ComposerController::composeOutgoing(const QString& typed, const QString& replyRef, quint64 replyPing,
                                            const QVector<MessageMarkup::Attachment>& attachments) const {
    // A DM is only ever between two people, so there is nobody to notify.
    // Channels can be linked from a DM too: both people are on this server.
    const QString linked = MessageMarkup::encodeChannelMentions(typed, uiController_->getMessageModel()->channelList());
    if (!inChannel()) return MessageMarkup::withReply(replyRef, MessageMarkup::withAttachments(attachments, linked));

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

    // People first, so a user and a role of the same name resolve to the user.
    const QString people = MessageMarkup::encodeMentions(linked, [&idByName](const QString& name) {
        return idByName.value(name.toLower(), 0);
    }, session_->canIn(session_->currentChannelId(), synapsys::model::MentionEveryone));
    const QString encoded = MessageMarkup::encodeRoleMentions(people, mentionableRoles());
    return MessageMarkup::withReply(replyRef, MessageMarkup::withAttachments(attachments, encoded), replyPing);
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

    if (isEditingMessage_) {
        // Its images stay, so an edit may take the text away and leave only them.
        if (typed.isEmpty() && editingAttachments_.isEmpty()) return;
        const QString content = composeOutgoing(typed, editingReplyRef_, editingReplyPing_, editingAttachments_);
        if (!session_->currentDmPeerId().isEmpty())
            dmMessageController_->sendDmMessageEdit(session_->currentDmPeerId(), editingMessageId_, content);
        else
            channelController_->sendMessageEdit(editingMessageId_, editingChannelId_, content);

        cancelMessageEdit();
        return;
    }

    if (typed.isEmpty() && attachments_->isEmpty()) return;

    // Held back while images are still uploading, and sent the moment the
    // last one is in; a failed one has to be taken off or it would go missing.
    sendWhenReady_ = false;
    if (!attachments_->allReady()) {
        if (attachments_->anyFailed()) {
            prompts_->warn(QCoreApplication::translate("ComposerAttachments", "messageBox.attachmentFailed.title"),
                           QCoreApplication::translate("ComposerAttachments", "messageBox.attachmentFailed.body"));
            return;
        }
        sendWhenReady_ = true;
        attachments_->setWaitingText(QCoreApplication::translate("ComposerAttachments", "label.sendingWhenUploaded"));
        return;
    }

    const QString content = composeOutgoing(typed, replyingToId_,
        ui_->inputMessage->replyMentionEnabled() ? replyingToAuthor_ : 0, attachments_->attachments());
    if (!deliver(content, attachments_)) return;
    ui_->inputMessage->clear();
    cancelReply();
}

bool ComposerController::deliver(const QString& content, ComposerAttachments* images) {
    if (!session_->currentDmPeerId().isEmpty()) {
        const QString peer = session_->currentDmPeerId();
        if (!dmMessageController_->sendDmMessage(peer, content)) return false;
        images->commitSent(true, !dmMessageController_->isEphemeral(peer));
        return true;
    }

    if (session_->currentChannelId() == 0) {
        prompts_->info(
            "No channel",
            "Please select a channel first."
        );
        return false;
    }

    if (!channelController_->canEncryptFor(QString::number(session_->currentChannelId()))) {
        prompts_->warn(
            QCoreApplication::translate("AppController", "messageBox.channelKeyMissing.title"),
            QCoreApplication::translate("AppController", "messageBox.channelKeyMissing.body")
        );
        return false;
    }

    socketManager_->sendMessage(
        Message(session_->user().username(), content, QString::number(session_->currentChannelId())),
        images->attachmentIds()
    );
    images->commitSent(false, true);
    return true;
}

// --- GIFs: picked, fetched whole, sent at once as a message of their own ---

void ComposerController::openGifPicker(QWidget* anchor) {
    if (!gifPicker_) {
        gifPicker_ = new GifPicker(gifs_, ui_->inputMessage->window());
        connect(gifPicker_, &GifPicker::chosen, this, &ComposerController::sendGif);
    }
    gifPicker_->popUp(anchor);
}

void ComposerController::sendGif(const GifPicker::Choice& choice) {
    if (!socketManager_->isConnected()) return;
    // Sent as a reply when one is being written, the way Discord does, and
    // the reply is done with; whatever was typed stays.
    if (gifSend_->isEmpty() && gifsToSend_.isEmpty()) {
        gifReplyRef_ = replyingToId_;
        gifReplyPing_ = ui_->inputMessage->replyMentionEnabled() ? replyingToAuthor_ : 0;
        cancelReply();
    }
    if (choice.favorite) {
        const QByteArray file = network::GifFavorites::instance().file(choice.key);
        if (!file.isEmpty()) gifSend_->addData(file, choice.name, session_->currentDmPeerId());
        return;
    }
    gifsToSend_.insert(choice.key, choice.name);
    gifs_->fetchFull(choice.key);
}

void ComposerController::sendQueuedGifs() {
    const QString content = composeOutgoing(QString(), gifReplyRef_, gifReplyPing_, gifSend_->attachments());
    if (!deliver(content, gifSend_)) gifSend_->clear();
    gifReplyRef_.clear();
    gifReplyPing_ = 0;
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
    editingAttachments_ = MessageMarkup::attachments(raw);
    // An edit changes the text; images come with new messages.
    ui_->inputMessage->setAttachmentsEnabled(false);
    UiMessageModel* model = uiController_->getMessageModel();
    ui_->inputMessage->setPlainText(MessageMarkup::decodeMentions(MessageMarkup::body(raw),
        [model](quint64 id) { return model->nameForUserId(id); },
        [model](quint64 id) { return model->nameForChannelId(id); },
        [model](quint64 id) { return model->nameForRoleId(id); }));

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
    editingAttachments_.clear();

    ui_->inputMessage->clear();
    ui_->inputMessage->setEditingIndicatorVisible(false);
    // Back to what the channel allows, not unconditionally on: a DM always
    // takes images, a channel only with the permission.
    const bool dm = !session_->currentDmPeerId().isEmpty();
    ui_->inputMessage->setAttachmentsEnabled(dm || session_->canIn(session_->currentChannelId(), synapsys::model::AttachFiles));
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
    // Uploaded for the conversation being left, and only fetchable there.
    sendWhenReady_ = false;
    attachments_->clear();
    gifSend_->clear();
    gifsToSend_.clear();
    if (gifPicker_) gifPicker_->hide();
}

} // namespace synapsys::controller