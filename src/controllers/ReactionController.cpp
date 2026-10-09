#include "ReactionController.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/model/Expressions.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/EmojiPicker/EmojiPicker.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScreen>

#include <algorithm>

namespace synapsys::controller {

namespace ex = synapsys::model::expressions;

ReactionController::ReactionController(QWidget* window, UiController* uiController, MessageController* messageController,
                                       network::SocketManager* socketManager, session::ClientSession* session,
                                       DmMessageController* dmMessages, ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), window_(window), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), dmMessages_(dmMessages), prompts_(prompts) {}

void ReactionController::connectSignals() {
    auto* delegate = static_cast<UiMessageDelegate*>(uiController_->chatPage()->form()->listMessages->itemDelegate());
    connect(delegate, &UiMessageDelegate::reactionToggled, this, &ReactionController::toggle);
    connect(delegate, &UiMessageDelegate::reactionPickerRequested, this, &ReactionController::openPicker);
    connect(uiController_, &UiController::reactionPickerRequested, this, &ReactionController::openPicker);
    connect(uiController_, &UiController::reactionClearRequested, this, &ReactionController::clearForEveryone);

    // What the server says changed, in the channel that is open.
    connect(messageController_, &MessageController::reactionChanged, this,
            [this](const QString& channelId, const QString& messageId, const QString& key, quint64 userId, bool on) {
        if (!session_->currentDmPeerId().isEmpty() || channelId != QString::number(session_->currentChannelId())) return;
        uiController_->getMessageModel()->setReaction(messageId, key, userId, on);
    });
    connect(messageController_, &MessageController::reactionCleared, this,
            [this](const QString& channelId, const QString& messageId, const QString& key) {
        if (!session_->currentDmPeerId().isEmpty() || channelId != QString::number(session_->currentChannelId())) return;
        uiController_->getMessageModel()->clearReaction(messageId, key);
    });
    connect(messageController_, &MessageController::reactionRefused, this, [this](const QString& error, int max) {
        QString body;
        if (error == QLatin1String("REACTION_LIMIT"))
            body = QCoreApplication::translate("ReactionController", "messageBox.reactionLimit.body").arg(max);
        else if (error == QLatin1String("TOO_MANY_OWN_REACTIONS"))
            body = QCoreApplication::translate("ReactionController", "messageBox.tooManyOwnReactions.body").arg(max > 0 ? max : 10);
        else if (error == QLatin1String("TIMED_OUT") || error == QLatin1String("CHANNEL_LOCKED"))
            body = messageController_->getErrorMessage(error);
        else
            body = QCoreApplication::translate("ReactionController", "messageBox.reactionFailed.body");
        prompts_->warn(QCoreApplication::translate("ReactionController", "messageBox.reactionFailed.title"), body);
    });
}

void ReactionController::toggle(const QModelIndex& index, const QString& key) {
    if (!index.isValid() || !ex::isReactionKey(key)) return;

    const quint64 me = uiController_->getMessageModel()->ownUserId();
    bool mine = false;
    for (const auto& r : index.data(UiMessageModel::ReactionsRole).value<QVector<synapsys::model::Reaction>>())
        if (r.key == key) mine = r.users.contains(me);

    send(index.data(UiMessageModel::MessageIdRole).toString(), key, !mine);
}

void ReactionController::send(const QString& messageId, const QString& key, bool on) {
    if (messageId.isEmpty()) return;

    const QString peer = session_->currentDmPeerId();
    if (!peer.isEmpty()) {
        const auto* model = uiController_->getMessageModel();
        const int row = model->rowForMessageId(messageId);

        // Here first: one kind too many is never sent.
        if (on && row >= 0) {
            const auto reactions = model->index(row).data(UiMessageModel::ReactionsRole).value<QVector<synapsys::model::Reaction>>();
            const bool known = std::any_of(reactions.cbegin(), reactions.cend(), [&key](const auto& r) { return r.key == key; });
            if (!known && reactions.size() >= ex::kMaxReactionsPerMessage) {
                prompts_->warn(QCoreApplication::translate("ReactionController", "messageBox.reactionFailed.title"),
                               QCoreApplication::translate("ReactionController", "messageBox.reactionLimit.body")
                                   .arg(ex::kMaxReactionsPerMessage));
                return;
            }
        }

        dmMessages_->sendDmReaction(peer, messageId, key, on);
        return;
    }

    if (!socketManager_->isConnected()) return;

    // Shown once the server says so, to everyone at once, this account too.
    socketManager_->sendSecureRequest(MAGIC_REACTION_SET, QJsonDocument(QJsonObject{
        {"messageId", messageId}, {"key", key}, {"on", on} }).toJson(QJsonDocument::Compact));
}

void ReactionController::openPicker(const QModelIndex& index, const QRect& anchor) {
    if (!index.isValid()) return;

    // Kept as a persistent index: the list may change while the picker is open.
    const QPersistentModelIndex message(index);
    pick(anchor, [this, message](const QString& key) {
        if (message.isValid()) toggle(message, key);
    });
}

void ReactionController::sendToChannel(const QString& messageId, const QString& key, bool on) {
    if (messageId.isEmpty() || !ex::isReactionKey(key) || !socketManager_->isConnected()) return;
    socketManager_->sendSecureRequest(MAGIC_REACTION_SET, QJsonDocument(QJsonObject{
        {"messageId", messageId}, {"key", key}, {"on", on} }).toJson(QJsonDocument::Compact));
}

void ReactionController::clearForEveryone(const QString& messageId, const QString& key) {
    if (messageId.isEmpty() || !ex::isReactionKey(key) || !socketManager_->isConnected()) return;

    // Shown gone once the server says so, to everyone at once.
    socketManager_->sendSecureRequest(MAGIC_REACTION_SET, QJsonDocument(QJsonObject{
        {"messageId", messageId}, {"key", key}, {"on", false}, {"all", true} }).toJson(QJsonDocument::Compact));
}

void ReactionController::pick(const QRect& anchor, std::function<void(const QString&)> chosen) {
    if (!picker_) {
        picker_ = new EmojiPicker(window_);
        picker_->setWindowFlags(Qt::Popup);
        uiController_->followServerIdentity(picker_);
        auto picked = [this](const QString& key) {
            picker_->hide();
            // Taken first: what it calls may open the picker again.
            const auto then = std::move(chosen_);
            chosen_ = nullptr;
            if (then) then(key);
        };
        connect(picker_, &EmojiPicker::emojiSelected, this, picked);
        connect(picker_, &EmojiPicker::customEmojiSelected, this, [picked](quint64 id) { picked(ex::customReactionKey(id)); });
    }

    chosen_ = std::move(chosen);
    picker_->adjustSize();

    // Above where it was asked from, flush with its left edge; kept on the screen.
    QPoint at(anchor.left(), anchor.top() - picker_->height() - 4);
    if (QScreen* screen = QGuiApplication::screenAt(anchor.center())) {
        const QRect avail = screen->availableGeometry();
        if (at.y() < avail.top()) at.setY(anchor.bottom() + 4);
        at.setX(std::clamp(at.x(), avail.left(), std::max(avail.left(), avail.right() - picker_->width())));
        at.setY(std::clamp(at.y(), avail.top(), std::max(avail.top(), avail.bottom() - picker_->height())));
    }

    picker_->move(at);
    picker_->show();
    picker_->raise();
}

}
