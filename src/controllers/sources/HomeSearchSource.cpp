/**
 * @file HomeSearchSource.cpp
 * @brief Implementation of HomeSearchSource.h.
 * @author SashexSRB
 */

#include "HomeSearchSource.h"

#include "src/controllers/chat/ChannelController.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/core/UiController.h"
#include "src/model/SearchText.h"
#include "src/model/ThreadFromServer.h"
#include "src/store/BlockedUsers.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/shared/SecureProtocol.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/content/CardText.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

namespace {
    /** @brief Longest excerpt of a result, before it is cut to fit. */
    constexpr int kExcerptLength = 400;

    QString text(const char* key) { return QCoreApplication::translate("SearchController", key); }
}

HomeSearchSource::HomeSearchSource(UiController* ui, MessageController* messages, network::SocketManager* socket,
                                   session::ClientSession* session, ChannelController* channels, QObject* parent)
    : SearchSource(parent), ui_(ui), messages_(messages), socket_(socket), session_(session), channels_(channels) {
    retry_ = new QTimer(this);
    retry_->setSingleShot(true);
    connect(retry_, &QTimer::timeout, this, &SearchSource::runAgain);
    connect(messages_, &MessageController::searchAnswered, this, &HomeSearchSource::onAnswer);
}

QString HomeSearchSource::placeholder() const {
    return text("placeholder.searchServer");
}

utils::SearchNames HomeSearchSource::names() const {
    utils::SearchNames n;
    UiMessageModel* model = ui_->getMessageModel();
    for (auto it = model->context()->userNames().constBegin(); it != model->context()->userNames().constEnd(); ++it) n.members.append({ it.key(), it.value() });
    for (auto it = model->context()->channelNames().constBegin(); it != model->context()->channelNames().constEnd(); ++it) n.channels.append({ it.key(), it.value() });
    return n;
}

SearchSource::Offer HomeSearchSource::offer() const {
    Offer o;
    o.keys = { QStringLiteral("from"), QStringLiteral("mentions"), QStringLiteral("in"), QStringLiteral("has"), QStringLiteral("pinned"),
               QStringLiteral("before"), QStringLiteral("after"), QStringLiteral("during") };
    o.kinds = { QStringLiteral("link"), QStringLiteral("image"), QStringLiteral("file"), QStringLiteral("video") };
    return o;
}

void HomeSearchSource::run(const utils::SearchQuery& query) {
    retry_->stop();
    active_ = true;
    query_ = query;
    appending_ = false;
    ask(QString());
}

void HomeSearchSource::loadMore() {
    if (!active_ || lastId_.isEmpty()) return;
    appending_ = true;
    ask(lastId_);
}

void HomeSearchSource::stop() {
    retry_->stop();
    active_ = false;
    ++requestId_;   // anything still on its way is no longer wanted
}

void HomeSearchSource::ask(const QString& olderThan) {
    if (!socket_->isConnected()) {
        emit message(text("label.searchOffline"));
        return;
    }

    QJsonObject req;
    req["requestId"] = ++requestId_;
    req["text"] = query_.text;

    auto ids = [](const QVector<quint64>& v) {
        QJsonArray out;
        for (quint64 id : v) out.append(QString::number(id));
        return out;
    };

    if (!query_.authorIds.isEmpty())  req["authorIds"] = ids(query_.authorIds);
    if (!query_.mentionIds.isEmpty()) req["mentionIds"] = ids(query_.mentionIds);
    if (!query_.channelIds.isEmpty()) req["channelIds"] = QJsonArray::fromStringList(query_.channelIds);
    if (query_.has)      req["has"] = query_.has;
    if (query_.pinned)   req["pinned"] = *query_.pinned;
    if (query_.afterMs)  req["after"] = static_cast<double>(*query_.afterMs);
    if (query_.beforeMs) req["before"] = static_cast<double>(*query_.beforeMs);
    if (!olderThan.isEmpty()) req["olderThan"] = olderThan;
    if (olderThan.isEmpty()) emit searching();

    socket_->sendSecureRequest(Magic::Search, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void HomeSearchSource::onAnswer(const QJsonObject& answer) {
    // Only the latest: an answer to what was typed before is no longer the question.
    if (answer.contains("requestId") && answer.value("requestId").toInt() != requestId_) return;
    if (!active_) return;

    const QString error = answer.value("error").toString();
    if (error == QLatin1String("INDEXING")) {
        emit message(text("label.searchIndexing").arg(answer.value("progress").toInt()));
        retry_->start(1000);
        return;
    }

    if (error == QLatin1String("RATE_LIMITED")) {
        const int seconds = std::clamp(answer.value("retryAfterSeconds").toInt(5), 1, 60);
        emit message(text("label.searchTooFast").arg(seconds));
        retry_->start(seconds * 1000);
        return;
    }

    if (!error.isEmpty()) {
        emit message(text("label.searchFailed"));
        return;
    }

    // The threads results are in, each under a channel the results' own say.
    if (!appending_) resultThreads_.clear();
    const QJsonObject threads = answer.value("threads").toObject();
    for (auto it = threads.constBegin(); it != threads.constEnd() && resultThreads_.size() < 1000; ++it) {
        const model::Thread t = model::threadFromServer(it.value().toObject());
        if (t.id == 0 || t.channelId == 0 || QString::number(t.id) != it.key() || t.id == t.channelId) continue;
        if (session_->channelPermissions(t.channelId) == 0 || session_->threadParent(t.channelId) != 0) continue;
        resultThreads_.insert(it.key(), t);
    }

    UiMessageModel* model = ui_->getMessageModel();
    QVector<SearchPanel::Result> results;
    qint64 leftOut = 0;
    for (const QJsonValue& v : answer.value("messages").toArray()) {
        const model::Message found = model::Message::fromJsonObject(v.toObject());

        // Nothing someone blocked wrote, nor what it was about; the count says as much.
        if (synapsys::network::BlockedUsers::instance().isBlocked(found.userId())) {
            ++leftOut;
            continue;
        }

        const model::Message m = messages_->decryptForDisplay(found);
        const QString excerpt = MessageDocument::plainExcerpt(synapsys::utils::cards::summary(m),
            [model](quint64 id) { return model->context()->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->context()->nameForChannelId(id); },
            [model](quint64 id) { return model->context()->nameForRoleId(id); });
        const QString author = m.username().isEmpty() ? model->context()->nameForUserId(m.userId()) : m.username();

        // In a thread: its channel, and the thread's name after it.
        const auto thread = resultThreads_.constFind(m.channelId());
        const QString where = thread == resultThreads_.constEnd()
            ? model->context()->nameForChannelId(m.channelId().toULongLong())
            : text("label.searchInThread").arg(model->context()->nameForChannelId(thread->channelId), thread->name);

        results.append({ m.id(), m.channelId(), where, author, m.timestamp(), excerpt });
    }

    if (!results.isEmpty()) lastId_ = results.last().messageId;
    else if (!appending_) lastId_.clear();
    const qint64 total = std::max<qint64>(0, static_cast<qint64>(answer.value("total").toDouble()) - leftOut);
    const bool append = appending_;
    appending_ = false;
    emit found(results, total, answer.value("more").toBool(), append);
}

void HomeSearchSource::activate(const SearchPanel::Result& r) {
    if (const auto thread = resultThreads_.constFind(r.channelId); thread != resultThreads_.constEnd())
        emit threadMessageRequested(*thread, r.messageId);
    else channels_->openMessage(r.channelId, r.messageId);
}

}
