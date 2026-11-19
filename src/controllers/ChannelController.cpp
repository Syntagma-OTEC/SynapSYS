#include "ChannelController.h"

#include "src/controllers/sources/ChannelSource.h"
#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/shared/SecureProtocol.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/ModerationNotice/ModerationNotice.h"
#include "src/ui/pages/ChatPage.h"
#include "src/model/ChannelType.h"
#include "src/shared/NCCrypt.h"
#include "ui_chatPage.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QScrollBar>
#include <QCoreApplication>
#include <QPersistentModelIndex>
#include <QStandardItem>
#include <QTimer>
#include <QDateTime>

#include "src/utils/DateTimeFormat.h"

namespace synapsys::controller {

ChannelController::ChannelController(
    Ui::ChatPage*          ui,
    UiController*            uiController,
    MessageController*       messageController,
    network::SocketManager*  socketManager,
    session::ClientSession*  session,
    const ChannelSources*    sources,
    QObject*                 parent
)
    : QObject(parent),
      ui_(ui),
      uiController_(uiController),
      messageController_(messageController),
      socketManager_(socketManager),
      session_(session), sources_(sources)
{
    Q_ASSERT(ui_);
    Q_ASSERT(uiController_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);

    flashTimer_ = new QTimer(this);
    flashTimer_->setSingleShot(true);
    connect(flashTimer_, &QTimer::timeout, this, [this] {
        static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setFlashedMessageId(QString());
        ui_->listMessages->viewport()->update();
    });
}

void ChannelController::connectSignals() {
    connect(ui_->channelTree->selectionModel(),
            &QItemSelectionModel::currentChanged,
            this, &ChannelController::onChannelSelected);

    // A stretch of the past: the next one at its end, the present on request.
    connect(ui_->listMessages, &UiMessageView::newerWanted, this, &ChannelController::requestNewerMessages);
    connect(ui_->listMessages, &UiMessageView::presentWanted, this, &ChannelController::jumpToPresent);
    connect(messageController_, &MessageController::aroundMessagesReceived, this, &ChannelController::onAroundMessages);
    connect(messageController_, &MessageController::newerMessagesReceived, this, &ChannelController::onNewerMessages);

    // Writing in the channel goes back to the present, where what was written shows.
    connect(messageController_, &MessageController::channelMessageArrived, this, [this](const synapsys::model::Message& m) {
        if (messageController_->isDetached() && isOpenChannel(m.channelId())
            && m.userId() == static_cast<quint64>(session_->user().userId()))
            jumpToPresent();
    });

    // A conversation is never detached.
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, [this] {
        if (session_->currentDmPeerId().isEmpty()) return;
        messageController_->setDetached(false);
        ui_->listMessages->setDetached(false);
        loadingNewer_ = false;
    });

    connect(ui_->listMessages->verticalScrollBar(), &QScrollBar::valueChanged,
        this, [this](int value) {
            if (value != ui_->listMessages->verticalScrollBar()->minimum()) return;
            if (const ChannelSource* source = sources_->current())
                if (MessageSource* messages = source->messages()) messages->loadOlder();
        });

    connect(uiController_, &UiController::requestChannelUpdate,
            this, &ChannelController::handleChannelsUpdate);

    // A role change, or a new tree, changes what the open channel allows.
    connect(session_, &session::ClientSession::permissionsChanged,
            this, &ChannelController::applyChannelPermissions);

    // Slow mode, a lock and a time-out count down where they are shown.
    moderationTick_ = new QTimer(this);
    moderationTick_->setInterval(1000);
    connect(moderationTick_, &QTimer::timeout, this, &ChannelController::refreshModeration);

    // The server refused one sent too soon, a race the composer's own count lost: its figure wins.
    connect(messageController_, &MessageController::slowModeRefused, this, [this](int seconds) {
        const quint64 open = session_->currentChannelId();
        if (open == 0) return;
        slowReadyAt_.insert(slowChannelOf(open), QDateTime::currentMSecsSinceEpoch() + qint64(seconds) * 1000);
        refreshModeration();
    });
    connect(session_, &session::ClientSession::rulesChanged,
            this, &ChannelController::applyChannelPermissions);

    connect(uiController_, &UiController::bulkDeleteMessagesRequested,
        this, &ChannelController::handleBulkDeleteMessages);
    connect(uiController_, &UiController::bulkMoveMessagesRequested,
        this, &ChannelController::handleBulkMoveMessages);
    connect(messageController_, &MessageController::bulkMessagesChanged,
    this, [this](const QString& channelId) {
        // Never "0" while a conversation is open: the list is shared with it.
        if (!isOpenChannel(channelId)) return;
        const quint64 open = session_->currentChannelId();
        // A forum's or a gallery's own requests follow the change.
        if (!model::listsMessages(session_->channelType(open))) return;

        uiController_->getMessageModel()->clear();
        loadMessagesForChannel(open);
    });

    // A page refused leaves nothing stuck: paging may ask again, and a first
    // page refused for the moment is asked for again once it may be.
    connect(messageController_, &MessageController::channelHistoryFailed, this,
        [this](const QString& channelId, const QString& error, int retryAfterSeconds) {
            if (!isOpenChannel(channelId)) return;

            loadingOlder_ = false;
            loadingNewer_ = false;
            if (error != QLatin1String("RATE_LIMITED") || !uiController_->getMessageModel()->messages().isEmpty()) return;

            const quint64 channel = channelId.toULongLong();
            QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this, channel] {
                if (session_->currentChannelId() != channel || !uiController_->getMessageModel()->messages().isEmpty()) return;
                loadMessagesForChannel(channel);
            });
        });

    // Whenever messages land, some of them may answer parents that are not
    // loaded. Coalesced, so a history page costs one lookup and not fifty.
    UiMessageModel* model = uiController_->getMessageModel();
    auto scheduleLookup = [this] {
        if (lookupScheduled_) return;
        lookupScheduled_ = true;
        QMetaObject::invokeMethod(this, [this] {
            lookupScheduled_ = false;
            requestMissingReplyParents();
        }, Qt::QueuedConnection);
    };
    connect(model, &QAbstractItemModel::modelReset, this, scheduleLookup);
    connect(model, &QAbstractItemModel::rowsInserted, this, scheduleLookup);

    connect(messageController_, &MessageController::messagesLookedUp,
            this, &ChannelController::onMessagesLookedUp);

    // Queued, so the page is in the model by the time the jump looks for its target.
    connect(messageController_, &MessageController::olderMessagesReceived, this,
        [this](const QString& channelId, const QVector<synapsys::model::Message>&, bool hasMore) {
            // A thread's pages are the thread's; this one's request is still out.
            if (!isOpenChannel(channelId)) return;

            loadingOlder_ = false;
            if (!hasMore) ui_->listMessages->historyStartReached();
            continuePendingJump(hasMore);
        }, Qt::QueuedConnection);
    connect(messageController_, &MessageController::channelHistoryReceived, this,
        [this](const QString& channelId, const QVector<synapsys::model::Message>& messages, bool hasMore) {
            if (!isOpenChannel(channelId)) return;

            // Only once nothing older is left does the welcome go above the first message.
            if (!hasMore) ui_->listMessages->historyStartReached();
            continuePendingJump(!messages.isEmpty());
        }, Qt::QueuedConnection);

    auto* delegate = static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate());
    connect(delegate, &UiMessageDelegate::replyPreviewClicked,
            this, &ChannelController::jumpToReplyParent);

    // The first unread message is further back than what is loaded: paged in until it is there.
    connect(ui_->listMessages, &UiMessageView::newMessagesAboveWanted, this, [this] {
        if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;

        pendingJumpId_.clear();
        pendingJumpChannelId_ = QString::number(session_->currentChannelId());
        jumpingToNew_ = true;
        jumpPagesLeft_ = 20;
        requestMoreMessages();
    });

    // Queued, so the rebuilt tree is in place: if the open channel was deleted
    // by an administrator, move to one that still exists.
    connect(messageController_, &MessageController::channelsLoaded, this, [this](const QJsonArray&) {
        if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;

        const QString open = QString::number(session_->currentChannelId());
        QStandardItemModel* channels = uiController_->getChannelModel();
        for (int cat = 0; cat < channels->rowCount(); ++cat) {
            QStandardItem* category = channels->item(cat);
            for (int r = 0; r < category->rowCount(); ++r)
                if (category->child(r)->data(PersistentIdRole).toString() == open) return;
        }
        switchToFirstAvailableChannel();
    }, Qt::QueuedConnection);
}

bool ChannelController::isOpenChannel(const QString& channelId) const {
    return session_->isOpenChannel(channelId);
}

void ChannelController::onChannelSelected(
    const QModelIndex& current,
    const QModelIndex& previous)
{
    Q_UNUSED(previous)

    // A category only folds: what is open stays open, a conversation too.
    if (current.isValid() && !current.parent().isValid()) return;

    // A thread opens beside its channel: the channel becomes the row in use,
    // opened if it is not, and the thread is opened once it is. After this
    // change of row is over, not inside it.
    if (isThreadRow(current)) {
        const QString threadId = current.data(PersistentIdRole).toString();
        const QPersistentModelIndex channel(current.parent());
        QMetaObject::invokeMethod(this, [this, channel, threadId] {
            if (!channel.isValid()) return;
            ui_->channelTree->setCurrentIndex(channel);
            emit threadRowActivated(threadId);
        }, Qt::QueuedConnection);
        return;
    }

    session_->setCurrentDmPeerId(QString());
    ui_->dmConversationsView->clearSelection();

    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setDmContext(false);

    if (!current.isValid()) {
        resetToNoChannelState();
        return;
    }

    auto* item = uiController_->getChannelModel()->itemFromIndex(current);
    if (!item) {
        resetToNoChannelState();
        return;
    }

    const QVariant idData = item->data(PersistentIdRole);
    if (!idData.isValid()) {
        resetToNoChannelState();
        return;
    }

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
    if (newId == 0 || newId == session_->currentChannelId()) return;

    session_->setCurrentChannelId(newId);
    const auto type = static_cast<model::ChannelType>(item->data(ChannelTypeRole).toInt());
    uiController_->chatPage()->channelBar()->setChannel(type, item->text());

    requestedRefs_.clear();
    loadingOlder_ = false;
    if (pendingJumpChannelId_ != QString::number(newId)) {
        pendingJumpId_.clear();
        pendingJumpChannelId_.clear();
    }
    jumpingToNew_ = false;

    uiController_->getMessageModel()->setRepliesResolveLocally(false);
    emit typingResetRequested();
    applyChannelPermissions();

    messageController_->setCurrentChannelId(QString::number(session_->currentChannelId()));
    uiController_->getMessageModel()->clear();
    ui_->listMessages->setChannelName(item->text(), type);
    emit composerResetRequested();

    // A channel not shown as its messages shows its own page, which asks for what it shows.
    uiController_->chatPage()->showChannelView(type);
    if (!model::listsMessages(type)) return;
    loadMessagesForChannel(newId);
}

void ChannelController::applyChannelPermissions() {
    using namespace model;
    // DMs are not channels; their composer is the DM controller's.
    if (!session_->currentDmPeerId().isEmpty()) return;

    const quint64 channel = session_->currentChannelId();
    auto* delegate = static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate());
    refreshModeration();
    if (channel == 0) {
        delegate->setCanManageMessages(false);
        delegate->setCanManageItems(false);
        delegate->setCanPinMessages(false);
        delegate->setCanStartThreads(false);
        return;
    }

    const bool send = sources_->can(ChannelAction::Post);
    ui_->inputMessage->setEnabled(send);

    // Held back by the rules: says so, and where they are. A time-out and a
    // lock say why and until when; refreshModeration() keeps that current.
    if (!send && session_->mustAgreeToRules())
        ui_->inputMessage->setPlaceholderText(QCoreApplication::translate("AppController", "placeholder.rulesFirst.text")
            .arg(uiController_->getMessageModel()->nameForChannelId(session_->rules().channel)));
    else if (send || (!session_->isTimedOut() && !session_->moderation(channel).lockActive(QDateTime::currentMSecsSinceEpoch())))
        ui_->inputMessage->setPlaceholderText(QCoreApplication::translate("AppController",
            send ? "placeholder.messageInput.text" : "placeholder.messageInputReadOnly.text"));

    if (auto* edit = qobject_cast<DynQTextEdit*>(ui_->inputMessage)) {
        edit->setAttachmentsEnabled(send && sources_->can(ChannelAction::Attach));
        edit->setCapLine(QString());
    }

    delegate->setCanManageMessages(sources_->can(ChannelAction::ManageMessages));
    delegate->setCanManageItems(sources_->can(ChannelAction::ManageItems));
    delegate->setCanPinMessages(sources_->can(ChannelAction::Pin));

    // A thread starts from a text channel's message, by one who may write there.
    delegate->setCanStartThreads(send && session_->threadParent(channel) == 0
                                 && session_->channelType(channel) == synapsys::model::ChannelType::Text);

    ui_->listMessages->viewport()->update();
}

namespace {
    /** @return A length as the composer says it: seconds, minutes, hours or days, rounded up. */
    QString lengthText(qint64 ms) {
        const qint64 seconds = std::max<qint64>(1, (ms + 999) / 1000);
        if (seconds < 60) return QCoreApplication::translate("ChannelController", "label.lengthSeconds").arg(seconds);
        if (seconds < 3600) return QCoreApplication::translate("ChannelController", "label.lengthMinutes").arg((seconds + 59) / 60);
        if (seconds < 2 * 86400) return QCoreApplication::translate("ChannelController", "label.lengthHours").arg((seconds + 3599) / 3600);
        return QCoreApplication::translate("ChannelController", "label.lengthDays").arg((seconds + 86399) / 86400);
    }

    /** @return A moment as the reader writes it: the time today, else the date and the time. */
    QString momentText(qint64 ms) {
        const QDateTime at = QDateTime::fromMSecsSinceEpoch(ms).toLocalTime();
        const QString time = DateTimeFormat::instance().formatTime(at.time());
        if (at.date() == QDate::currentDate()) return time;
        return QStringLiteral("%1 %2").arg(DateTimeFormat::instance().formatDate(at.date()), time);
    }
}

quint64 ChannelController::slowChannelOf(quint64 channelId) const {
    const quint64 parent = session_->threadParent(channelId);
    return parent != 0 ? parent : channelId;
}

int ChannelController::slowModeWait(quint64 channelId) const {
    using namespace model;
    if (channelId == 0) return 0;
    if (session_->moderation(channelId).slowSeconds == 0) return 0;
    if (session_->canIn(channelId, ManageMessages) || session_->canIn(channelId, ManageChannels)) return 0;

    const qint64 left = slowReadyAt_.value(slowChannelOf(channelId)) - QDateTime::currentMSecsSinceEpoch();
    return left > 0 ? static_cast<int>((left + 999) / 1000) : 0;
}

void ChannelController::noteSent(quint64 channelId) {
    using namespace model;
    const int slow = session_->moderation(channelId).slowSeconds;
    if (slow == 0 || session_->canIn(channelId, ManageMessages) || session_->canIn(channelId, ManageChannels)) return;

    slowReadyAt_.insert(slowChannelOf(channelId), QDateTime::currentMSecsSinceEpoch() + qint64(slow) * 1000);
    refreshModeration();
}

void ChannelController::refreshModeration() {
    using namespace model;
    ChannelBar* bar = uiController_->chatPage()->channelBar();
    const quint64 channel = session_->currentDmPeerId().isEmpty() ? session_->currentChannelId() : 0;
    if (channel == 0) {
        uiController_->chatPage()->clearComposerNotice();
        moderationTick_->stop();
        return;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const session::ClientSession::ChannelModeration m = session_->moderation(channel);
    const bool send = sources_->can(ChannelAction::Post);
    bool ticking = false;

    // Slow mode, with this account's wait while it lasts.
    QString slow;
    if (m.slowSeconds > 0) {
        slow = QCoreApplication::translate("ChannelController", "label.slowModeChip").arg(lengthText(qint64(m.slowSeconds) * 1000));
        if (const int wait = slowModeWait(channel); wait > 0 && send) {
            slow += QStringLiteral(" · ") + QCoreApplication::translate("ChannelController", "label.slowModeWait")
                                                .arg(lengthText(qint64(wait) * 1000));
            ticking = true;
        }
    }

    // A lock, and whether it leaves this account writing.
    QString lock;
    const bool locked = m.lockActive(now);
    if (locked) {
        lock = m.lockUntilMs == 0 ? QCoreApplication::translate("ChannelController", "label.lockedChip")
                                  : QCoreApplication::translate("ChannelController", "label.lockedUntilChip").arg(momentText(m.lockUntilMs));
        if (send) lock += QStringLiteral(" · ") + QCoreApplication::translate("ChannelController", "label.lockYouCanPost");
        ticking = ticking || m.lockUntilMs != 0;
    }
    bar->setModeration(slow, lock, locked && !send);

    // Why the composer is closed, in its place: a time-out first, then the lock.
    ChatPage* page = uiController_->chatPage();
    if (!send && !session_->mustAgreeToRules() && session_->timedOutUntil()) {
        const qint64 until = session_->timedOutUntil();
        page->setComposerNotice(ui::ModerationTone::TimedOut, QCoreApplication::translate("ChannelController", "notice.timedOut")
            .arg(momentText(until), lengthText(until - now)));
        ticking = true;
    } else if (!send && !session_->mustAgreeToRules() && locked) {
        QString who = uiController_->getMessageModel()->nameForUserId(m.lockedBy);
        if (who.isEmpty()) who = QCoreApplication::translate("ChannelController", "label.aModerator");

        QStringList open;
        for (quint64 role : m.exempt)
            if (const auto def = session_->role(role)) open << def->name;

        QStringList text;
        text << (m.lockUntilMs == 0
            ? QCoreApplication::translate("ChannelController", "notice.lockedOpenEnded").arg(who)
            : QCoreApplication::translate("ChannelController", "notice.lockedUntil").arg(who, momentText(m.lockUntilMs)));
        if (!open.isEmpty())
            text << QCoreApplication::translate("ChannelController", "notice.lockedOpenTo").arg(open.join(QStringLiteral(", ")));
        text << QCoreApplication::translate("ChannelController", "notice.lockedRead");
        page->setComposerNotice(ui::ModerationTone::Locked, text.join(QLatin1Char(' ')));
    } else {
        page->clearComposerNotice();
    }

    if (ticking && !moderationTick_->isActive()) moderationTick_->start();
    else if (!ticking) moderationTick_->stop();
}

void ChannelController::resetToNoChannelState() {
    uiController_->chatPage()->channelBar()->clear();
    uiController_->chatPage()->clearComposerNotice();
    uiController_->chatPage()->showMessages();
    emit composerResetRequested();
    emit typingResetRequested();

    session_->setCurrentChannelId(0);
    messageController_->setCurrentChannelId(QString());
    uiController_->getMessageModel()->clear();
    ui_->listMessages->setChannelName(QString());
    ui_->listMessages->viewport()->update();
    ui_->inputMessage->setEnabled(false);

    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setDmContext(false);
    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setCanManageMessages(false);
    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setCanManageItems(false);
    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setCanPinMessages(false);
    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setCanStartThreads(false);

    ui_->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInputNoChannel.text")
    );
}

void ChannelController::handleChannelsUpdate(const QByteArray& payload) {
    if (payload.isEmpty()) {
        qDebug() << "[Channel] Empty payload — skipping send";
        return;
    }

    socketManager_->sendSecureRequest(MAGIC_CHANNEL_UPDATE, payload, LAYER_AEAD);
}

void ChannelController::loadMessagesForChannel(uint64_t channelId) {
    // The newest page: the present, whatever was shown before.
    messageController_->setDetached(false);
    ui_->listMessages->setDetached(false);
    loadingNewer_ = false;

    if (!socketManager_->isConnected()) return;

    // Opened a moment ago and kept up since: nothing to ask.
    if (messageController_->replayCachedHistory(QString::number(channelId))) return;

    QJsonObject req;
    req["channelId"] = QString::number(channelId);
    socketManager_->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact),
        LAYER_AEAD
    );
}

void ChannelController::requestMoreMessages() {
    if (!socketManager_->isConnected() || session_->currentChannelId() == 0) return;
    if (loadingOlder_) return;

    QString oldest = uiController_->getMessageModel()->oldestMessageId();
    if (oldest.isEmpty()) return;

    loadingOlder_ = true;

    QJsonObject req;
    req["channelId"] = QString::number(session_->currentChannelId());
    req["before"]    = oldest;
    req["limit"]     = 50;

    socketManager_->sendSecureRequest(
        MAGIC_CHANNEL_HISTORY,
        QJsonDocument(req).toJson(QJsonDocument::Compact)
    );
}

bool ChannelController::canEncryptFor(const QString& channelId) const {
    return messageController_->hasChannelKey(channelId);
}

void ChannelController::sendMessageEdit(
    const QString& messageId,
    const QString& channelId,
    const QString& newContent)
{
    if (!socketManager_->isConnected()) return;

    if (!canEncryptFor(channelId)) {
        qWarning() << "Not editing a message in channel" << channelId << "- its key is not known";
        return;
    }

    // Re-encrypt with NCCrypt before sending
    uint32_t key = messageController_->getChannelKey(channelId);
    NCCrypt crypt(key);
    QString encrypted = QString::fromStdString(crypt.msgEncrypt(newContent.toStdString()));

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;
    obj["content"]   = encrypted;

    socketManager_->sendSecureRequest(
        MAGIC_MSG_EDIT,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void ChannelController::sendMessageDelete(
    const QString& messageId,
    const QString& channelId)
{
    if (!socketManager_->isConnected()) return;

    QJsonObject obj;
    obj["messageId"] = messageId;
    obj["channelId"] = channelId;

    socketManager_->sendSecureRequest(
        MAGIC_MSG_DELETE,
        QJsonDocument(obj).toJson(QJsonDocument::Compact)
    );
}

void ChannelController::handleBulkDeleteMessages(const QStringList& messageIds) {
    if (messageIds.isEmpty() || session_->currentChannelId() == 0) return;

    QJsonObject obj;
    obj["channelId"] = QString::number(session_->currentChannelId());

    QJsonArray idsArray;
    for (const auto& id : messageIds) idsArray.append(id);
    obj["messageIds"] = idsArray;

    socketManager_->sendSecureRequest(MAGIC_MSG_BULK_DELETE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void ChannelController::handleBulkMoveMessages(const QStringList& messageIds, const QString& targetChannelId) {
    if (messageIds.isEmpty() || targetChannelId.isEmpty() || session_->currentChannelId() == 0) return;
    if (!canEncryptFor(targetChannelId)) {
        qWarning() << "Not moving messages to channel" << targetChannelId << "- its key is not known";
        return;
    }

    uint32_t targetKey = messageController_->getChannelKey(targetChannelId);
    NCCrypt crypt(targetKey);

    auto* model = uiController_->getMessageModel();
    QJsonArray itemsArray;

    for (const auto& id : messageIds) {
        for (int row = 0; row < model->rowCount(); ++row) {
            QModelIndex idx = model->index(row);
            if (idx.data(UiMessageModel::MessageIdRole).toString() != id) continue;
            if (idx.data(UiMessageModel::DeletedRole).toBool()) break; // nothing to re-encrypt, skip
            // A card stays where it was answered: its answers are sealed under that channel's key.
            if (idx.data(UiMessageModel::CardRole).isValid()) break;

            QString plaintext = idx.data(UiMessageModel::ContentRole).toString();
            QString reEncrypted = QString::fromStdString(crypt.msgEncrypt(plaintext.toStdString()));

            QJsonObject item;
            item["messageId"] = id;
            item["content"]   = reEncrypted;
            itemsArray.append(item);
            break;
        }
    }

    if (itemsArray.isEmpty()) return;

    QJsonObject obj;
    obj["targetChannelId"] = targetChannelId;
    obj["items"] = itemsArray;
    socketManager_->sendSecureRequest(MAGIC_MSG_BULK_MOVE, QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

void ChannelController::requestMissingReplyParents() {
    if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;
    if (!socketManager_->isConnected()) return;

    QJsonArray batch;
    auto flush = [&] {
        if (batch.isEmpty()) return;
        socketManager_->sendSecureRequest(MAGIC_MSG_LOOKUP,
            QJsonDocument(QJsonObject{ {"ids", batch} }).toJson(QJsonDocument::Compact));
        batch = QJsonArray();
    };

    for (const QString& ref : uiController_->getMessageModel()->unresolvedReplyRefs()) {
        if (requestedRefs_.contains(ref)) continue;
        requestedRefs_.insert(ref);
        batch.append(ref);
        if (batch.size() == 50) flush();
    }

    flush();
}

void ChannelController::onMessagesLookedUp(const QVector<synapsys::model::Message>& messages, const QStringList& missing) {
    if (!session_->currentDmPeerId().isEmpty()) return;

    // Each is decrypted under its own channel's key: a parent that was moved
    // lives somewhere else now.
    QList<synapsys::model::Message> plain;
    plain.reserve(messages.size());
    for (const auto& m : messages) plain.append(messageController_->decryptForDisplay(m));

    UiMessageModel* model = uiController_->getMessageModel();
    model->addReferencedMessages(plain);
    model->markReferencesMissing(missing);
}

void ChannelController::jumpToReplyParent(const QModelIndex& index) {
    const QString ref = index.data(UiMessageModel::ReplyRefRole).toString();
    if (ref.isEmpty()) return;

    UiMessageModel* model = uiController_->getMessageModel();
    const int row = model->rowForMessageId(ref);
    if (row >= 0) {
        scrollToAndFlash(row);
        return;
    }

    // A DM's history is all loaded already; a channel's parent may be further
    // back, or somewhere else.
    if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;
    if (index.data(UiMessageModel::ReplyPreviewRole).toMap().value("state").toString() == QLatin1String("deleted")) return;

    pendingJumpId_ = ref;
    jumpPagesLeft_ = 20;

    const QString current = QString::number(session_->currentChannelId());
    const QString elsewhere = model->referencedChannelId(ref);
    if (!elsewhere.isEmpty() && elsewhere != current) {
        pendingJumpChannelId_ = elsewhere;
        QStandardItemModel* channels = uiController_->getChannelModel();
        for (int cat = 0; cat < channels->rowCount(); ++cat) {
            QStandardItem* category = channels->item(cat);
            for (int r = 0; r < category->rowCount(); ++r) {
                QStandardItem* item = category->child(r);
                if (item->data(PersistentIdRole).toString() != elsewhere) continue;
                ui_->channelTree->setCurrentIndex(item->index());
                return;
            }
        }
        pendingJumpId_.clear();
        pendingJumpChannelId_.clear();
        return;
    }

    pendingJumpChannelId_ = current;
    requestMoreMessages();
}

void ChannelController::jumpToMessage(const QString& messageId) {
    if (messageId.isEmpty()) return;

    // A forum's messages are its posts, read where its list is: the post opens.
    const quint64 open = session_->currentChannelId();
    if (session_->currentDmPeerId().isEmpty() && open != 0 && session_->threadParent(open) == 0
        && session_->channelType(open) == model::ChannelType::Forum) {
        emit forumPostRequested(messageId);
        return;
    }

    const int row = uiController_->getMessageModel()->rowForMessageId(messageId);
    if (row >= 0) {
        scrollToAndFlash(row);
        return;
    }

    // A conversation's history is all here already; a channel's comes in around it.
    if (!session_->currentDmPeerId().isEmpty() || session_->currentChannelId() == 0) return;

    jumpingToNew_ = false;
    requestAround(messageId);
}

void ChannelController::openMessage(const QString& channelId, const QString& messageId) {
    if (channelId.isEmpty() || messageId.isEmpty()) return;
    if (isOpenChannel(channelId)) {
        jumpToMessage(messageId);
        return;
    }

    QStandardItemModel* channels = uiController_->getChannelModel();
    for (int cat = 0; cat < channels->rowCount(); ++cat) {
        QStandardItem* category = channels->item(cat);
        for (int r = 0; r < category->rowCount(); ++r) {
            QStandardItem* item = category->child(r);
            if (item->data(PersistentIdRole).toString() != channelId) continue;

            // A forum's messages are its posts, which open once the forum is: told before it is selected.
            if (session_->channelType(channelId.toULongLong()) == model::ChannelType::Forum) {
                emit forumPostRequested(messageId);
                ui_->channelTree->setCurrentIndex(item->index());
                return;
            }

            // Looked for once the channel's newest page is in.
            jumpingToNew_ = false;
            pendingJumpId_ = messageId;
            pendingJumpChannelId_ = channelId;
            ui_->channelTree->setCurrentIndex(item->index());
            return;
        }
    }
}

void ChannelController::requestAround(const QString& messageId) {
    if (!socketManager_->isConnected() || session_->currentChannelId() == 0) return;

    pendingJumpId_ = messageId;
    pendingJumpChannelId_ = QString::number(session_->currentChannelId());

    QJsonObject req;
    req["channelId"] = pendingJumpChannelId_;
    req["around"]    = messageId;
    req["limit"]     = 50;

    socketManager_->sendSecureRequest(MAGIC_CHANNEL_HISTORY, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void ChannelController::requestNewerMessages() {
    if (!messageController_->isDetached() || loadingNewer_ || !socketManager_->isConnected()) return;
    const QString newest = uiController_->getMessageModel()->newestMessageId();
    if (newest.isEmpty() || session_->currentChannelId() == 0) return;

    loadingNewer_ = true;

    QJsonObject req;
    req["channelId"] = QString::number(session_->currentChannelId());
    req["after"]     = newest;
    req["limit"]     = 50;

    socketManager_->sendSecureRequest(MAGIC_CHANNEL_HISTORY, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

QList<synapsys::model::Message> ChannelController::forDisplay(const QVector<synapsys::model::Message>& messages) const {
    QList<synapsys::model::Message> out;
    out.reserve(messages.size());
    const QString open = QString::number(session_->currentChannelId());
    for (const auto& m : messages) {
        // Only the open channel's: each message is decrypted with its own channel's key.
        if (m.channelId() != open) continue;
        if (m.content().isEmpty() && !m.deleted() && m.kind().isEmpty()) continue;
        out.append(messageController_->decryptForDisplay(m));
    }
    return out;
}

void ChannelController::onAroundMessages(const QString& channelId, const QString& aroundId,
                                         const QVector<synapsys::model::Message>& messages, bool hasOlder, bool hasNewer) {
    if (!isOpenChannel(channelId) || aroundId != pendingJumpId_) return;

    pendingJumpId_.clear();
    pendingJumpChannelId_.clear();
    loadingOlder_ = false;
    loadingNewer_ = false;

    UiMessageModel* model = uiController_->getMessageModel();
    messageController_->setDetached(hasNewer);
    ui_->listMessages->historyStartUnknown();
    model->setMessages(forDisplay(messages));
    ui_->listMessages->setDetached(hasNewer);
    if (!hasOlder) ui_->listMessages->historyStartReached();

    const int row = model->rowForMessageId(aroundId);
    // Once the view has laid the stretch out, so the message is where it will be drawn.
    if (row >= 0)
        QMetaObject::invokeMethod(this, [this, aroundId] {
            const int r = uiController_->getMessageModel()->rowForMessageId(aroundId);
            if (r >= 0) scrollToAndFlash(r);
        }, Qt::QueuedConnection);
}

void ChannelController::onNewerMessages(const QString& channelId, const QVector<synapsys::model::Message>& messages, bool hasNewer) {
    loadingNewer_ = false;
    if (!isOpenChannel(channelId) || !messageController_->isDetached()) return;

    uiController_->getMessageModel()->appendMessages(forDisplay(messages));
    if (!hasNewer) attachToPresent();
}

void ChannelController::attachToPresent() {
    // What came live meanwhile, after what is loaded and not already in it.
    bool gap = false;
    const QVector<synapsys::model::Message> held = messageController_->takeHeld(&gap);

    // The oldest of them was dropped for room: they do not follow what is loaded, so the present is loaded again.
    if (gap) {
        jumpToPresent();
        return;
    }

    messageController_->setDetached(false);
    ui_->listMessages->setDetached(false);
    uiController_->getMessageModel()->appendMessages(forDisplay(held));
}

void ChannelController::jumpToPresent() {
    if (session_->currentChannelId() == 0) return;

    pendingJumpId_.clear();
    pendingJumpChannelId_.clear();
    loadingOlder_ = false;
    uiController_->getMessageModel()->clear();
    ui_->listMessages->historyStartUnknown();
    loadMessagesForChannel(session_->currentChannelId());
}

void ChannelController::continuePendingJump(bool hasMore) {
    if (jumpingToNew_) {
        UiMessageModel* model = uiController_->getMessageModel();
        if (pendingJumpChannelId_ != QString::number(session_->currentChannelId()) || !model->hasNewMessages()) {
            jumpingToNew_ = false;
            return;
        }

        if (model->newMessagesRow() >= 0) {
            jumpingToNew_ = false;
            pendingJumpChannelId_.clear();
            ui_->listMessages->jumpToNewMessages();
            return;
        }

        if (hasMore && --jumpPagesLeft_ > 0) requestMoreMessages();
        else jumpingToNew_ = false;
        return;
    }

    if (pendingJumpId_.isEmpty()) return;
    if (pendingJumpChannelId_ != QString::number(session_->currentChannelId())) return;

    const int row = uiController_->getMessageModel()->rowForMessageId(pendingJumpId_);
    if (row >= 0) {
        pendingJumpId_.clear();
        pendingJumpChannelId_.clear();
        scrollToAndFlash(row);
        return;
    }

    // Further back than what is loaded: the stretch around it, in one request.
    if (hasMore) {
        requestAround(pendingJumpId_);
        return;
    }

    pendingJumpId_.clear();
    pendingJumpChannelId_.clear();
}

void ChannelController::scrollToAndFlash(int row) {
    UiMessageModel* model = uiController_->getMessageModel();
    const QModelIndex idx = model->index(row);
    ui_->listMessages->scrollTo(idx, QAbstractItemView::PositionAtCenter);

    auto* delegate = static_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate());
    delegate->setFlashedMessageId(idx.data(UiMessageModel::MessageIdRole).toString());
    ui_->listMessages->viewport()->update();
    flashTimer_->start(1600);
}

void ChannelController::switchToFirstAvailableChannel() {
    auto* model = uiController_->getChannelModel();
    for (int cat = 0; cat < model->rowCount(); ++cat) {
        QStandardItem* category = model->item(cat);
        for (int row = 0; row < category->rowCount(); ++row) {
            QStandardItem* channelItem = category->child(row);
            QVariant idData = channelItem->data(PersistentIdRole);
            if (!idData.isValid()) continue;

            QString idStr = idData.userType() == QMetaType::QString
                ? idData.toString() : QString::number(idData.toULongLong());
            if (idStr.isEmpty() || idStr.startsWith("temp-") || idStr == "0") continue;

            QModelIndex idx = channelItem->index();
            ui_->channelTree->setCurrentIndex(idx);
            onChannelSelected(idx, QModelIndex());
            return;
        }
    }

    // No channels at all: nothing to switch to, so nothing stays open.
    resetToNoChannelState();
}

} // namespace synapsys::controller