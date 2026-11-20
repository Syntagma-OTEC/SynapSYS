#include "ReactionController.h"

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/sources/ChannelSources.h"

#include "src/ui/PopupArea.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/model/Expressions.h"
#include "src/shared/SecureProtocol.h"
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

ReactionController::ReactionController(const ControllerContext& context, QWidget* window, DmMessageController* dmMessages, QObject* parent)
    : QObject(parent), context_(context), window_(window), dmMessages_(dmMessages) {}

void ReactionController::connectSignals() {
    auto* delegate = context_.ui->chatPage()->form()->listMessages->ownDelegate();
    connect(delegate, &UiMessageDelegate::reactionToggled, this, &ReactionController::toggle);
    connect(delegate, &UiMessageDelegate::reactionPickerRequested, this, &ReactionController::openPicker);
    connect(context_.ui, &UiController::reactionPickerRequested, this, &ReactionController::openPicker);
    connect(context_.ui, &UiController::reactionToggleRequested, this, &ReactionController::toggle);
    connect(context_.ui, &UiController::reactionClearRequested, this, &ReactionController::clearForEveryone);

    // What the server says changed, in the channel that is open.
    connect(context_.messages, &MessageController::reactionChanged, this,
            [this](const QString& channelId, const QString& messageId, const QString& key, quint64 userId, bool on) {
        if (!context_.session->isOpenChannel(channelId)) return;
        context_.ui->getMessageModel()->setReaction(messageId, key, userId, on);
    });
    connect(context_.messages, &MessageController::reactionCleared, this,
            [this](const QString& channelId, const QString& messageId, const QString& key) {
        if (!context_.session->isOpenChannel(channelId)) return;
        context_.ui->getMessageModel()->clearReaction(messageId, key);
    });
    connect(context_.messages, &MessageController::reactionRefused, this, [this](const QString& error, int max) {
        QString body;
        if (error == QLatin1String("REACTION_LIMIT"))
            body = QCoreApplication::translate("ReactionController", "messageBox.reactionLimit.body").arg(max);
        else if (error == QLatin1String("TOO_MANY_OWN_REACTIONS"))
            body = QCoreApplication::translate("ReactionController", "messageBox.tooManyOwnReactions.body").arg(max > 0 ? max : 10);
        else if (error == QLatin1String("TIMED_OUT") || error == QLatin1String("CHANNEL_LOCKED"))
            body = context_.messages->getErrorMessage(error);
        else
            body = QCoreApplication::translate("ReactionController", "messageBox.reactionFailed.body");
        context_.prompts->warn(QCoreApplication::translate("ReactionController", "messageBox.reactionFailed.title"), body);
    });
}

void ReactionController::toggle(const QModelIndex& index, const QString& key) {
    if (!index.isValid() || !ex::isReactionKey(key)) return;

    const auto* rows = qobject_cast<const UiMessageModel*>(index.model());
    const quint64 me = rows ? rows->ownUserId() : 0;
    bool mine = false;
    for (const auto& r : index.data(UiMessageModel::ReactionsRole).value<QVector<synapsys::model::Reaction>>())
        if (r.key == key) mine = r.users.contains(me);

    send(index.data(UiMessageModel::MessageIdRole).toString(), key, !mine);
}

void ReactionController::send(const QString& messageId, const QString& key, bool on) {
    if (messageId.isEmpty()) return;

    const QString peer = context_.session->currentDmPeerId();
    if (!peer.isEmpty()) {
        const auto* model = context_.ui->getMessageModel();
        const int row = model->rowForMessageId(messageId);

        // Here first: one kind too many is never sent.
        if (on && row >= 0) {
            const auto reactions = model->index(row).data(UiMessageModel::ReactionsRole).value<QVector<synapsys::model::Reaction>>();
            const bool known = std::any_of(reactions.cbegin(), reactions.cend(), [&key](const auto& r) { return r.key == key; });
            if (!known && reactions.size() >= ex::kMaxReactionsPerMessage) {
                context_.prompts->warn(QCoreApplication::translate("ReactionController", "messageBox.reactionFailed.title"),
                               QCoreApplication::translate("ReactionController", "messageBox.reactionLimit.body")
                                   .arg(ex::kMaxReactionsPerMessage));
                return;
            }
        }

        dmMessages_->sendDmReaction(peer, messageId, key, on);
        return;
    }

    const ChannelSource* source = context_.sources->current();
    MessageSource* messages = source ? source->messages() : nullptr;
    if (!messages) return;
    const MessageSource::Outcome outcome = messages->react(messageId, key, on);
    if (!outcome.done && !outcome.title.isEmpty()) context_.prompts->warn(outcome.title, outcome.text);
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
    if (messageId.isEmpty() || !ex::isReactionKey(key) || !context_.socket->isConnected()) return;
    context_.socket->sendSecureRequest(MAGIC_REACTION_SET, QJsonDocument(QJsonObject{
        {"messageId", messageId}, {"key", key}, {"on", on} }).toJson(QJsonDocument::Compact));
}

void ReactionController::clearForEveryone(const QString& messageId, const QString& key) {
    if (messageId.isEmpty() || !ex::isReactionKey(key) || !context_.socket->isConnected()) return;

    // Shown gone once the server says so, to everyone at once.
    context_.socket->sendSecureRequest(MAGIC_REACTION_SET, QJsonDocument(QJsonObject{
        {"messageId", messageId}, {"key", key}, {"on", false}, {"all", true} }).toJson(QJsonDocument::Compact));
}

void ReactionController::pick(const QRect& anchor, std::function<void(const QString&)> chosen) {
    if (!picker_) {
        picker_ = new EmojiPicker(window_);
        picker_->setWindowFlags(Qt::Popup);
        context_.ui->followServerIdentity(picker_);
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
    {
        // Inside the window it opens over, and no larger than it.
        const QRect avail = synapsys::ui::popupArea(picker_, anchor.center());
        synapsys::ui::fitInto(picker_, avail);
        if (at.y() < avail.top()) at.setY(anchor.bottom() + 4);
        at.setX(std::clamp(at.x(), avail.left(), std::max(avail.left(), avail.right() - picker_->width())));
        at.setY(std::clamp(at.y(), avail.top(), std::max(avail.top(), avail.bottom() - picker_->height())));
    }

    picker_->move(at);
    picker_->show();
    picker_->raise();
}

}
