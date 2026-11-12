#include "ChannelUnreadController.h"

#include "src/network/BlockedUsers.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/network/ReadStateStore.h"
#include "src/network/SecureProtocol.h"
#include "src/model/ChannelType.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/UnreadBadge.h"
#include "src/utils/MessageMarkup.h"
#include "ui_chatPage.h"

#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardItemModel>
#include <QTimer>

#include <algorithm>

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

ChannelUnreadController::ChannelUnreadController(Ui::ChatPage*         ui,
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

    connect(session_, &session::ClientSession::currentChannelChanged,
            this, &ChannelUnreadController::onCurrentChannelChanged);

    // Refused for the moment: what was not answered is asked again once it may be.
    connect(messageController_, &MessageController::requestRefusedForNow, this,
            [this](quint32 responseMagic, const QString&, int retryAfterSeconds) {
        if (responseMagic != MAGIC_CHANNEL_UNREAD_RESPONSE) return;
        QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this] {
            const QStringList again(unanswered_.cbegin(), unanswered_.cend());
            askUnread(again);
        });
    });
    connect(messageController_, &MessageController::channelHistoryReceived,
            this, &ChannelUnreadController::placeNewMessagesLine);
    connect(messageController_, &MessageController::olderMessagesReceived,
            this, &ChannelUnreadController::placeNewMessagesLine);

    // An empty channel, looked at, is read from its start: whatever comes later is new.
    connect(messageController_, &MessageController::channelHistoryReceived, this,
            [this](const QString& channelId, const QVector<Message>& page, bool) {
        if (!store_ || !page.isEmpty() || !isBeingRead(channelId)) return;
        if (store_->setLastRead(channelId, QStringLiteral("1"))) scheduleSave();
    });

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
    asked_.clear();
    unanswered_.clear();
    newest_.clear();
    lineChannelId_.clear();
    emit anyUnreadChanged(false);
}

void ChannelUnreadController::reloadFromDisk() {
    if (!store_ || account_.isEmpty()) return;

    // Not saved first: the file is newer than anything held here.
    saveTimer_->stop();
    store_ = std::make_unique<network::ReadStateStore>(account_);
    unread_.clear();
    asked_.clear();
    unanswered_.clear();
    applyAllToTree();
}

void ChannelUnreadController::onLoggedIn(const User& user) {
    const QString account = user.accountId().isEmpty() ? QString::number(user.userId()) : user.accountId();
    if (store_) store_->save();
    store_ = std::make_unique<network::ReadStateStore>(account);
    account_ = account;
    unread_.clear();
    // A new connection, after a drop too: whatever was written meanwhile never reached this one.
    asked_.clear();
    unanswered_.clear();
}

void ChannelUnreadController::onChannelsLoaded(const QJsonArray& structure) {
    applyAllToTree();
    if (!store_ || !socketManager_->isConnected()) return;

    QSet<QString> shown;
    QStringList fresh;
    for (const QJsonValue& cat : structure) {
        for (const QJsonValue& ch : cat.toObject().value("channels").toArray()) {
            const QString id = ch.toObject().value("id").toString();
            if (id.isEmpty()) continue;
            shown.insert(id);
            if (!asked_.contains(id)) fresh << id;
        }
    }
    askUnread(fresh);

    asked_ = std::move(shown);
    unanswered_.intersect(asked_);
}

void ChannelUnreadController::askUnread(const QStringList& channels) {
    if (!store_ || !socketManager_->isConnected()) return;

    // The server takes at most 200 channels per query.
    QJsonArray query;
    auto flush = [&] {
        if (query.isEmpty()) return;
        socketManager_->sendSecureRequest(MAGIC_CHANNEL_UNREAD_QUERY,
            QJsonDocument(QJsonObject{ {"channels", query} }).toJson(QJsonDocument::Compact));
        query = QJsonArray();
    };

    for (const QString& id : channels) {
        unanswered_.insert(id);
        query.append(QJsonObject{ {"channelId", id}, {"after", store_->lastRead(id)} });
        if (query.size() == 200) flush();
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
        // Only what was asked about: a channel the server names unasked is
        // none of this list's, nor of the file it is saved in.
        if (channelId.isEmpty() || !asked_.contains(channelId)) continue;

        unanswered_.remove(channelId);
        if (!newestId.isEmpty()) newest_.insert(channelId, newestId);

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

            // Someone blocked does not light the channel, as no mention of theirs counts.
            if (synapsys::network::BlockedUsers::instance().contains(QString::number(msg.userId()))) continue;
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

    // A thread's messages are read in the thread, not counted against its channel.
    if (session_->threadParent(channelId.toULongLong()) != 0) {
        newest_.insert(channelId, message.id());
        return;
    }

    // Only a channel in the tree: one the server names besides is not kept.
    if (!asked_.contains(channelId)) return;
    newest_.insert(channelId, message.id());
    const quint64 me = static_cast<quint64>(session_->user().userId());

    // Writing in a channel is reading it.
    if (message.userId() == me || isBeingRead(channelId)) {
        markRead(channelId, message.id());
        return;
    }

    if (message.deleted()) return;
    if (synapsys::network::BlockedUsers::instance().contains(QString::number(message.userId()))) return;

    // Open behind another window: the line goes above the first that came meanwhile.
    UiMessageModel* model = uiController_->getMessageModel();
    if (session_->currentDmPeerId().isEmpty() && QString::number(session_->currentChannelId()) == channelId
        && !model->hasNewMessages() && lineChannelId_.isEmpty())
        model->setNewMessagesLine(message.id());

    Unread& u = unread_[channelId];
    u.unread = true;
    if (mentionsMe(message, true)) ++u.mentions;
    applyToTree(channelId);
}

void ChannelUnreadController::onCurrentChannelChanged(quint64 channelId) {
    // Left, or opened again: called unread by hand no longer keeps it so.
    held_.clear();
    lineChannelId_.clear();
    lineAfter_ = 0;
    lineCandidate_ = 0;
    if (!store_ || channelId == 0 || !session_->currentDmPeerId().isEmpty()) return;

    // Never read here: nothing to call new.
    const QString id = QString::number(channelId);
    const quint64 after = store_->lastRead(id).toULongLong();
    if (after == 0) return;
    lineChannelId_ = id;
    lineAfter_ = after;
}

void ChannelUnreadController::placeNewMessagesLine(const QString& channelId, const QVector<Message>& page, bool hasMore) {
    if (lineChannelId_.isEmpty() || channelId != lineChannelId_) return;
    if (!session_->currentDmPeerId().isEmpty() || QString::number(session_->currentChannelId()) != channelId) {
        lineChannelId_.clear();
        return;
    }

    // By id, which grows with time: the oldest newer than the last read,
    // from someone else, is where the line goes; one at or before the last
    // read in the page says nothing older is unread.
    const quint64 me = static_cast<quint64>(session_->user().userId());
    bool reachedRead = !hasMore;
    for (const Message& m : page) {
        const quint64 id = m.id().toULongLong();
        if (id == 0) continue;
        if (id <= lineAfter_) {
            reachedRead = true;
            continue;
        }
        if (m.deleted() || m.userId() == me) continue;
        if (lineCandidate_ == 0 || id < lineCandidate_) lineCandidate_ = id;
    }

    UiMessageModel* model = uiController_->getMessageModel();
    if (reachedRead) {
        if (lineCandidate_ != 0) model->setNewMessagesLine(QString::number(lineCandidate_));
        lineChannelId_.clear();
    } else if (lineCandidate_ != 0) {
        // Unread all the way up: older history has to come in before the line has a place.
        model->setNewMessagesAbove(true);
    }
}

void ChannelUnreadController::markCurrentChannelRead() {
    if (!store_ || !session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;

    const QString channelId = QString::number(session_->currentChannelId());
    if (!isBeingRead(channelId)) return;

    // A forum or a gallery shows what is in it without the message list: looked at, it is read.
    if (!model::listsMessages(session_->channelType(session_->currentChannelId()))) {
        markRead(channelId, newest_.value(channelId));
        return;
    }

    markRead(channelId, uiController_->getMessageModel()->newestMessageId());
}

void ChannelUnreadController::markChannelsRead(const QStringList& channelIds) {
    if (!store_) return;

    for (const QString& channelId : channelIds) {
        if (!asked_.contains(channelId)) continue;
        markRead(channelId, newest_.value(channelId));
    }

    // Read, so the line saying where the new part began has nothing left to say.
    if (session_->currentDmPeerId().isEmpty() && channelIds.contains(QString::number(session_->currentChannelId())))
        uiController_->getMessageModel()->clearNewMessagesLine();
}

void ChannelUnreadController::markUnreadFrom(const QString& channelId, const QString& messageId) {
    if (!store_ || !asked_.contains(channelId) || messageId.toULongLong() == 0) return;
    if (!store_->unreadFrom(channelId, messageId)) return;
    scheduleSave();

    // Open: it stays as it is called until it is left, the line above that message.
    const bool open = session_->currentDmPeerId().isEmpty() && QString::number(session_->currentChannelId()) == channelId;
    if (open) {
        held_ = channelId;
        uiController_->getMessageModel()->setNewMessagesLine(messageId);
    }

    // Bold at once; the server says how much is unread from there, and how much of it names this account.
    unread_[channelId].unread = true;
    applyToTree(channelId);
    askUnread({ channelId });
}

QHash<QString, QString> ChannelUnreadController::readPositions() const {
    return store_ ? store_->positions() : QHash<QString, QString>();
}

bool ChannelUnreadController::applySyncedRead(const QString& channelId, const QString& messageId) {
    if (!store_ || !store_->setLastRead(channelId, messageId)) return false;
    scheduleSave();

    // What is unread from the new position is the server's to say; a channel never asked about waits for its turn.
    if (asked_.contains(channelId)) askUnread({ channelId });
    return true;
}

bool ChannelUnreadController::isBeingRead(const QString& channelId) const {
    return channelId != held_
        && session_->currentDmPeerId().isEmpty()
        && session_->currentChannelId() != 0
        && QString::number(session_->currentChannelId()) == channelId
        && QGuiApplication::applicationState() == Qt::ApplicationActive;
}

bool ChannelUnreadController::mentionsMe(const Message& message, bool live) const {
    const quint64 me = static_cast<quint64>(session_->user().userId());
    if (me == 0 || message.deleted()) return false;

    // A mention by someone blocked is no mention: no number on the channel.
    if (synapsys::network::BlockedUsers::instance().contains(QString::number(message.userId()))) return false;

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
    if (channelId == held_) held_.clear();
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
            emit anyUnreadChanged(!unread_.isEmpty());
            return;
        }
    }

    // Not in the list (yet): what is unread changed all the same.
    emit anyUnreadChanged(!unread_.isEmpty());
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

    emit anyUnreadChanged(!unread_.isEmpty());
}

void ChannelUnreadController::scheduleSave() {
    // Started once, not restarted: under steady traffic a restart on every
    // message put the save off for as long as the messages kept coming.
    if (!saveTimer_->isActive()) saveTimer_->start(2000);
}

}
