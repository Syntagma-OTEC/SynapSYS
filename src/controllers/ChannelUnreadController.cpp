#include "ChannelUnreadController.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/network/ReadStateStore.h"
#include "src/network/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/dialogs/ChannelManagerDialog.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/utils/MessageMarkup.h"
#include "ui_mainwindow.h"

#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardItemModel>
#include <QTimer>

namespace MessageMarkup = synapsys::utils::MessageMarkup;
using synapsys::model::Message;
using synapsys::model::User;

namespace synapsys::controller {

namespace {
    QString idOf(const QStandardItem* item) {
        const QVariant id = item->data(PersistentIdRole);
        return id.userType() == QMetaType::QString ? id.toString() : QString::number(id.toULongLong());
    }
}

ChannelUnreadController::ChannelUnreadController(Ui::MainWindow*         ui,
                                                 UiController*           uiController,
                                                 MessageController*      messageController,
                                                 network::SocketManager* socketManager,
                                                 session::ClientSession* session,
                                                 QObject*                parent)
    : QObject(parent),
      ui_(ui),
      uiController_(uiController),
      messageController_(messageController),
      socketManager_(socketManager),
      session_(session)
{
    Q_ASSERT(ui_ && uiController_ && messageController_ && socketManager_ && session_);

    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    connect(saveTimer_, &QTimer::timeout, this, [this] { if (store_) store_->save(); });
}

ChannelUnreadController::~ChannelUnreadController() {
    if (store_ && saveTimer_->isActive()) store_->save();
}

void ChannelUnreadController::connectSignals() {
    connect(messageController_, &MessageController::loginSuccessful,
            this, &ChannelUnreadController::onLoggedIn);

    // Queued: the channel list is rebuilt from the same signal, and has to
    // exist before its rows can be marked.
    connect(messageController_, &MessageController::channelsLoaded,
            this, &ChannelUnreadController::onChannelsLoaded, Qt::QueuedConnection);

    connect(messageController_, &MessageController::unreadStateReceived,
            this, &ChannelUnreadController::onUnreadStateReceived);
    connect(messageController_, &MessageController::channelMessageArrived,
            this, &ChannelUnreadController::onChannelMessageArrived);

    // History landing, or a new message in the open channel, both move the
    // newest loaded message, which is what "read" means.
    UiMessageModel* model = uiController_->getMessageModel();
    connect(model, &QAbstractItemModel::modelReset, this, &ChannelUnreadController::markCurrentChannelRead);
    connect(model, &QAbstractItemModel::rowsInserted, this, &ChannelUnreadController::markCurrentChannelRead);

    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) markCurrentChannelRead();
    });
}

void ChannelUnreadController::reset() {
    if (store_) store_->save();
    saveTimer_->stop();
    store_.reset();
    unread_.clear();
}

void ChannelUnreadController::onLoggedIn(const User& user) {
    const QString account = user.accountId().isEmpty() ? QString::number(user.userId()) : user.accountId();
    if (store_) store_->save();
    store_ = std::make_unique<network::ReadStateStore>(account);
    unread_.clear();
}

void ChannelUnreadController::onChannelsLoaded(const QJsonArray& structure) {
    applyAllToTree();
    if (!store_ || !socketManager_->isConnected()) return;

    // The server takes at most 200 channels per query.
    QJsonArray query;
    auto flush = [&] {
        if (query.isEmpty()) return;
        socketManager_->sendSecureRequest(MAGIC_CHANNEL_UNREAD_QUERY,
            QJsonDocument(QJsonObject{ {"channels", query} }).toJson(QJsonDocument::Compact));
        query = QJsonArray();
    };

    for (const QJsonValue& cat : structure) {
        for (const QJsonValue& ch : cat.toObject().value("channels").toArray()) {
            const QString id = ch.toObject().value("id").toString();
            if (id.isEmpty()) continue;
            query.append(QJsonObject{ {"channelId", id}, {"after", store_->lastRead(id)} });
            if (query.size() == 200) flush();
        }
    }
    flush();
}

void ChannelUnreadController::onUnreadStateReceived(const QJsonArray& channels) {
    if (!store_) return;
    const quint64 me = static_cast<quint64>(session_->user().userId());

    for (const QJsonValue& v : channels) {
        const QJsonObject entry = v.toObject();
        const QString channelId = entry["channelId"].toString();
        const QString newestId  = entry["newestId"].toString();
        if (channelId.isEmpty()) continue;

        // Never read on this machine: start from now rather than calling a
        // whole history unread.
        if (store_->lastRead(channelId).isEmpty()) {
            if (store_->setLastRead(channelId, newestId)) scheduleSave();
            unread_.remove(channelId);
            applyToTree(channelId);
            continue;
        }

        if (isBeingRead(channelId)) {
            markRead(channelId, newestId);
            continue;
        }

        Unread u;
        for (const QJsonValue& m : entry["messages"].toArray()) {
            const Message msg = Message::fromJsonObject(m.toObject());
            if (msg.deleted() || msg.userId() == me) continue;
            u.unread = true;
            if (mentionsMe(msg, false)) ++u.mentions;
        }

        if (u.unread) unread_.insert(channelId, u);
        else          unread_.remove(channelId);
        applyToTree(channelId);
    }
}

void ChannelUnreadController::onChannelMessageArrived(const Message& message) {
    if (!store_) return;
    const QString channelId = message.channelId();
    const quint64 me = static_cast<quint64>(session_->user().userId());

    // Writing in a channel is reading it.
    if (message.userId() == me || isBeingRead(channelId)) {
        markRead(channelId, message.id());
        return;
    }
    if (message.deleted()) return;

    Unread& u = unread_[channelId];
    u.unread = true;
    if (mentionsMe(message, true)) ++u.mentions;
    applyToTree(channelId);
}

void ChannelUnreadController::markCurrentChannelRead() {
    if (!store_ || !session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;

    const QString channelId = QString::number(session_->currentChannelId());
    if (!isBeingRead(channelId)) return;

    markRead(channelId, uiController_->getMessageModel()->newestMessageId());
}

bool ChannelUnreadController::isBeingRead(const QString& channelId) const {
    return session_->currentDmPeerId().isEmpty()
        && session_->currentChannelId() != 0
        && QString::number(session_->currentChannelId()) == channelId
        && QGuiApplication::applicationState() == Qt::ApplicationActive;
}

bool ChannelUnreadController::mentionsMe(const Message& message, bool live) const {
    const quint64 me = static_cast<quint64>(session_->user().userId());
    if (me == 0 || message.deleted()) return false;
    const Message plain = messageController_->decryptForDisplay(message);
    if (MessageMarkup::mentions(plain.content(), me)) return true;

    const QString body = MessageMarkup::body(plain.content());
    // A role of ours, where the server let the author ping it.
    const QVector<quint64> mine = session_->user().roles();
    const QVector<quint64> stamped = message.mentionRoles();
    for (quint64 role : MessageMarkup::mentionedRoles(body))
        if (stamped.contains(role) && mine.contains(role)) return true;

    if (!message.mentionEveryone()) return false;
    return MessageMarkup::mentionsEveryone(body) || (live && MessageMarkup::mentionsHere(body));
}

void ChannelUnreadController::markRead(const QString& channelId, const QString& messageId) {
    if (channelId.isEmpty()) return;
    if (store_ && store_->setLastRead(channelId, messageId)) scheduleSave();
    if (unread_.remove(channelId) > 0) applyToTree(channelId);
}

void ChannelUnreadController::applyToTree(const QString& channelId) {
    QStandardItemModel* model = uiController_->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* item = category->child(row);
            if (idOf(item) != channelId) continue;

            const Unread u = unread_.value(channelId);
            item->setData(u.unread, UnreadBadge::ChannelUnreadRole);
            item->setData(u.mentions, UnreadBadge::ChannelMentionCountRole);
            return;
        }
    }
}

void ChannelUnreadController::applyAllToTree() {
    QStandardItemModel* model = uiController_->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* item = category->child(row);
            const Unread u = unread_.value(idOf(item));
            item->setData(u.unread, UnreadBadge::ChannelUnreadRole);
            item->setData(u.mentions, UnreadBadge::ChannelMentionCountRole);
        }
    }
}

void ChannelUnreadController::scheduleSave() {
    saveTimer_->start(2000);
}

}
