/**
 * @file InboxController.cpp
 * @brief Implementation of InboxController.h.
 * @author SashexSRB
 */

#include "InboxController.h"

#include "src/controllers/chat/ChannelController.h"
#include "src/controllers/chat/MessageController.h"
#include "NotificationController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/SearchText.h"
#include "src/model/ThreadFromServer.h"
#include "src/store/BlockedUsers.h"
#include "src/store/NotifySettings.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/base/widgets/PanelButton.h"
#include "src/ui/sidebar/ChannelTreeRoles.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/content/CardText.h"
#include "src/content/Pings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSettings>
#include <QStandardItemModel>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

namespace search = synapsys::model::search;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("InboxController", key); }

    constexpr int kExcerptLength = 300;

    /** @return The protocol's ping bits for a filter. */
    int pingsOf(InboxPanel::Filter filter) {
        switch (filter) {
            case InboxPanel::Filter::You:      return search::PingYou;
            case InboxPanel::Filter::Roles:    return search::PingRoles;
            case InboxPanel::Filter::Everyone: return search::PingEveryone;
            default:                           return search::PingAll;
        }
    }

    const QString kFilterKey = QStringLiteral("inbox/filter");
}

InboxController::InboxController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                 network::SocketManager* socketManager, session::ClientSession* session,
                                 ChannelController* channelController, NotificationController* notifications, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), channelController_(channelController), notifications_(notifications),
      panel_(page->inboxPanel()) {
    Q_ASSERT(page_ && uiController_ && messageController_ && socketManager_ && session_ && channelController_ && notifications_);

    retry_ = new QTimer(this);
    retry_->setSingleShot(true);

    // The filter last picked on this device.
    const int saved = QSettings().value(kFilterKey, static_cast<int>(InboxPanel::Filter::You)).toInt();
    panel_->setFilter(static_cast<InboxPanel::Filter>(std::clamp(saved, 0, static_cast<int>(InboxPanel::Filter::Everyone))));
}

void InboxController::connectSignals() {
    connect(page_->button(ChatPage::RightPanel::Inbox), &QToolButton::clicked, this, [this] { page_->isShown(ChatPage::RightPanel::Inbox) ? close() : open(); });
    connect(panel_, &InboxPanel::closeRequested, this, &InboxController::close);
    connect(panel_, &InboxPanel::itemActivated, this, &InboxController::activate);
    connect(panel_, &InboxPanel::markAllReadRequested, this, &InboxController::markAllRead);
    connect(panel_, &InboxPanel::moreWanted, this, [this] {
        if (panel_->items().isEmpty()) return;
        appending_ = true;
        ask(panel_->items().last().messageId);
    });
    connect(panel_, &InboxPanel::filterChanged, this, [this] {
        QSettings().setValue(kFilterKey, static_cast<int>(panel_->filter()));
        appending_ = false;
        ask();
    });
    connect(retry_, &QTimer::timeout, this, [this] { if (page_->isShown(ChatPage::RightPanel::Inbox)) ask(); });

    connect(messageController_, &MessageController::inboxAnswered, this, &InboxController::onAnswer);

    // A ping while the inbox is not up counts on its button.
    connect(notifications_, &NotificationController::pinged, this, [this] {
        if (!page_->isShown(ChatPage::RightPanel::Inbox)) setNewCount(newCount_ + 1);
    });

    // How many are new, once per login: when the channels and this device's settings are both known.
    connect(messageController_, &MessageController::channelsLoaded, this, [this] {
        channelsKnown_ = true;
        askCount();
    });
    connect(&network::NotifySettings::instance(), &network::NotifySettings::changed, this, &InboxController::askCount);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        channelsKnown_ = false;
        counted_ = false;
        countRequest_ = 0;
        threads_.clear();
        setNewCount(0);
        close();
    });
}

qint64 InboxController::seenMs() const {
    const QString account = session_->dmAccountId();
    return account.isEmpty() ? 0 : QSettings().value(QStringLiteral("inbox/seen/") + account).toLongLong();
}

void InboxController::setSeen(qint64 ms) {
    const QString account = session_->dmAccountId();
    if (!account.isEmpty()) QSettings().setValue(QStringLiteral("inbox/seen/") + account, ms);
}

void InboxController::setNewCount(int count) {
    newCount_ = std::max(0, count);
    page_->button(ChatPage::RightPanel::Inbox)->setBadge(newCount_);
}

void InboxController::askCount() {
    if (counted_ || !channelsKnown_ || !network::NotifySettings::instance().isOpen() || !socketManager_->isConnected()) return;
    counted_ = true;

    // Never opened here: from now on, so a first login is not a wall of old pings.
    const qint64 seen = seenMs();
    if (seen == 0) {
        setSeen(QDateTime::currentMSecsSinceEpoch());
        return;
    }

    QJsonObject req;
    req["requestId"] = countRequest_ = ++requestId_;
    req["pings"] = search::PingAll;
    req["skipChannelIds"] = skipped();
    req["after"] = static_cast<double>(seen);
    socketManager_->sendSecureRequest(Magic::Inbox, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void InboxController::onPostReminded() {
    if (page_->isShown(ChatPage::RightPanel::Inbox)) {
        appending_ = false;
        ask();
    } else if (counted_) {
        setNewCount(newCount_ + 1);
    }
}

void InboxController::open() {
    // New since last time: marked on the cards, and no longer counted on the button.
    freshAfterMs_ = seenMs();
    setSeen(QDateTime::currentMSecsSinceEpoch());
    panel_->setNewCount(newCount_);
    setNewCount(0);

    page_->show(ChatPage::RightPanel::Inbox, true);
    appending_ = false;
    ask();
}

void InboxController::close() {
    retry_->stop();
    page_->show(ChatPage::RightPanel::Inbox, false);
}

QJsonArray InboxController::skipped() const {
    QJsonArray out;
    const auto& settings = network::NotifySettings::instance();
    const QStringList muted = settings.mutedPlaces();
    if (muted.isEmpty()) return out;

    // A muted category: each of its channels; a channel: itself. Its threads the server leaves out with it.
    const QSet<QString> places(muted.cbegin(), muted.cend());
    const QStandardItemModel* channels = uiController_->getChannelModel();
    for (int row = 0; channels && row < channels->rowCount(); ++row) {
        const QStandardItem* category = channels->item(row);
        const bool all = places.contains(category->data(PersistentIdRole).toString());
        for (int i = 0; i < category->rowCount() && out.size() < search::kInboxMaxSkipped; ++i) {
            const QString id = category->child(i)->data(PersistentIdRole).toString();
            if (id.toULongLong() != 0 && (all || places.contains(id))) out.append(id);
        }
    }
    return out;
}

void InboxController::ask(const QString& olderThan) {
    if (!socketManager_->isConnected()) {
        panel_->setMessage(text("label.inboxOffline"));
        return;
    }

    QJsonObject req;
    req["requestId"] = ++requestId_;
    const InboxPanel::Filter filter = panel_->filter();
    req["pings"] = pingsOf(filter);

    // Muted places count only under All.
    if (filter != InboxPanel::Filter::All) {
        const QJsonArray skip = skipped();
        if (!skip.isEmpty()) req["skipChannelIds"] = skip;
    }
    if (!olderThan.isEmpty()) req["olderThan"] = olderThan;
    if (olderThan.isEmpty()) panel_->setLoading();

    socketManager_->sendSecureRequest(Magic::Inbox, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void InboxController::onAnswer(const QJsonObject& answer) {
    const int id = answer.value("requestId").toInt();

    // The count: how many since the inbox was last opened, unless one opened it meanwhile.
    if (id != 0 && id == countRequest_) {
        countRequest_ = 0;
        if (answer.contains("error") || page_->isShown(ChatPage::RightPanel::Inbox)) return;
        setNewCount(newCount_ + static_cast<int>(std::clamp(answer.value("total").toDouble(), 0.0, 9999.0)));
        return;
    }

    // Only the latest: an answer to an earlier filter is no longer the question.
    if (id != requestId_ || !page_->isShown(ChatPage::RightPanel::Inbox)) return;

    const QString error = answer.value("error").toString();
    if (error == QLatin1String("INDEXING")) {
        panel_->setMessage(text("label.inboxIndexing").arg(answer.value("progress").toInt()));
        retry_->start(1000);
        return;
    }
    if (error == QLatin1String("RATE_LIMITED")) {
        const int seconds = std::clamp(answer.value("retryAfterSeconds").toInt(5), 1, 60);
        panel_->setMessage(text("label.inboxTooFast").arg(seconds));
        retry_->start(seconds * 1000);
        return;
    }
    if (!error.isEmpty()) {
        panel_->setMessage(text("label.inboxFailed"));
        return;
    }

    // The threads among the places, so a card in one opens it.
    if (!appending_) threads_.clear();
    const QJsonObject threads = answer.value("threads").toObject();
    for (auto it = threads.constBegin(); it != threads.constEnd() && threads_.size() < 1000; ++it) {
        const model::Thread t = model::threadFromServer(it.value().toObject());
        if (t.id == 0 || t.channelId == 0 || QString::number(t.id) != it.key() || t.id == t.channelId) continue;
        if (session_->channelPermissions(t.channelId) == 0 || session_->threadParent(t.channelId) != 0) continue;
        threads_.insert(it.key(), t);
    }

    UiMessageModel* model = uiController_->getMessageModel();
    const quint64 me = session_->user().userId();
    const QVector<quint64> roles = session_->user().roles();
    QVector<InboxPanel::Item> items;

    // Posts their authors asked this account to read, on top: "Please read" and the title, at when it was reminded.
    QSet<QString> reminded;
    const QJsonArray reminders = answer.value("reminders").toArray();
    for (int i = 0; i < reminders.size() && i < search::kPageSize; ++i) {
        const QJsonObject r = reminders.at(i).toObject();
        const model::Message found = model::Message::fromJsonObject(r.value("message").toObject());
        if (found.type() != model::MessageKind::Post || !session_->canIn(found.channelId().toULongLong(), model::ViewChannel)) continue;
        if (network::BlockedUsers::instance().isBlocked(found.userId())) continue;

        const model::Message m = messageController_->decryptForDisplay(found);
        const QDateTime at = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(r.value("at").toDouble()));
        const QString author = m.username().isEmpty() ? model->context()->nameForUserId(m.userId()) : m.username();
        reminded.insert(m.id());
        items.append({ { m.id(), m.channelId(), QStringLiteral("#") + model->context()->nameForChannelId(m.channelId().toULongLong()), author, at,
                         text("label.pleaseRead").arg(utils::cards::postOf(m).title.simplified()) }, InboxPanel::Kind::Reminder,
                       freshAfterMs_ > 0 && at.toMSecsSinceEpoch() > freshAfterMs_ });
    }

    const QJsonArray messages = answer.value("messages").toArray();
    for (int i = 0; i < messages.size() && i < search::kPageSize; ++i) {
        const model::Message found = model::Message::fromJsonObject(messages.at(i).toObject());

        // The server leaves out the blocked, the account's own and what it cannot see; checked again here all the same.
        if (found.userId() == me || network::BlockedUsers::instance().isBlocked(found.userId())) continue;
        if (reminded.contains(found.id())) continue;
        const auto inThread = threads_.constFind(found.channelId());
        const quint64 place = inThread != threads_.constEnd() ? inThread->channelId : found.channelId().toULongLong();
        if (!session_->canIn(place, model::ViewChannel)) continue;

        // How it pings, from its words as the notifications read them.
        const model::Message m = messageController_->decryptForDisplay(found);
        const QString words = m.type() == model::MessageKind::Post || m.type() == model::MessageKind::Forum ? utils::cards::postOf(m).body
                            : m.type() == model::MessageKind::Media ? utils::cards::mediaOf(m).title
                            : m.content();
        InboxPanel::Kind kind = InboxPanel::Kind::You;
        switch (utils::pingOf(words, found, me, roles).kind) {
            case utils::Ping::Reply:    kind = InboxPanel::Kind::Reply; break;
            case utils::Ping::Role:     kind = InboxPanel::Kind::Role; break;
            case utils::Ping::Everyone: kind = InboxPanel::Kind::Everyone; break;
            default: break;
        }

        const QString excerpt = MessageDocument::plainExcerpt(utils::cards::summary(m),
            [model](quint64 id) { return model->context()->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->context()->nameForChannelId(id); },
            [model](quint64 id) { return model->context()->nameForRoleId(id); });
        const QString author = m.username().isEmpty() ? model->context()->nameForUserId(m.userId()) : m.username();

        // In a thread: its channel, and the thread's name after it.
        const auto thread = threads_.constFind(m.channelId());
        const QString where = thread == threads_.constEnd()
            ? QStringLiteral("#") + model->context()->nameForChannelId(m.channelId().toULongLong())
            : text("label.inThread").arg(model->context()->nameForChannelId(thread->channelId), thread->name);

        items.append({ { m.id(), m.channelId(), where, author, m.timestamp(), excerpt }, kind,
                       freshAfterMs_ > 0 && m.timestamp().toMSecsSinceEpoch() > freshAfterMs_ });
    }

    panel_->setItems(items, answer.value("more").toBool(), appending_);
    appending_ = false;
}

void InboxController::activate(int index) {
    if (index < 0 || index >= panel_->items().size()) return;

    const InboxPanel::Item& item = panel_->items().at(index);
    if (const auto thread = threads_.constFind(item.channelId); thread != threads_.constEnd())
        emit threadMessageRequested(*thread, item.messageId);
    else
        channelController_->openMessage(item.channelId, item.messageId);
}

void InboxController::markAllRead() {
    // Nothing new any more: the marks go, and the count with them.
    setSeen(QDateTime::currentMSecsSinceEpoch());
    freshAfterMs_ = QDateTime::currentMSecsSinceEpoch();
    panel_->clearFresh();
    panel_->setNewCount(0);
    setNewCount(0);
}

}
