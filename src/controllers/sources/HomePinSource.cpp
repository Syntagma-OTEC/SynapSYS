/**
 * @file HomePinSource.cpp
 * @brief Implementation of HomePinSource.h.
 * @author SashexSRB
 */

#include "HomePinSource.h"

#include "src/controllers/core/UiController.h"

#include "src/controllers/chat/ChannelController.h"
#include "src/controllers/chat/MessageController.h"
#include "src/controllers/sources/ChannelSource.h"
#include "src/model/SearchText.h"
#include "src/store/BlockedUsers.h"
#include "src/network/SocketManager.h"
#include "src/shared/SecureProtocol.h"
#include "src/ui/chat/markdown/MessageDocument.h"
#include "src/ui/chat/UiMessageModel.h"
#include "src/content/CardText.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <utility>

#include <algorithm>
#include <limits>

namespace synapsys::controller {

namespace {
    namespace search = synapsys::model::search;

    constexpr int kExcerptLength = 200;

    /** @brief The pins' searches count from here, clear of the search panel's, which share the answer. */
    constexpr int kFirstSearchRequest = 1 << 30;

    /** @return The next pins' search number, wrapping around, never into the search panel's. */
    int nextSearchRequest() {
        static int last = kFirstSearchRequest;
        last = last == std::numeric_limits<int>::max() ? kFirstSearchRequest : last + 1;
        return last;
    }
}

HomePinSource::HomePinSource(const ControllerContext& wiring, const ChannelSource* owner, quint64 channelId, QObject* parent)
    : PinSource(parent), w_(wiring), owner_(owner), channel_(QString::number(channelId)) {
    searchRetry_ = new QTimer(this);
    searchRetry_->setSingleShot(true);
    connect(searchRetry_, &QTimer::timeout, this, [this] { requestSearch(); });

    connect(w_.messages, &MessageController::pinsReceived, this,
            [this](const QString& channelId, const QList<model::Message>& messages, bool more, int total, bool first) {
        // While words are typed, the list is what the search found.
        if (!open_ || channelId != channel_ || !words_.isEmpty()) return;
        if (!first && !pageAsked_) return;

        pageAsked_ = false;
        if (!messages.isEmpty()) {
            nextAt_ = messages.last().pinnedAt();
            nextId_ = messages.last().id();
        }

        // A cursor that cannot be sent back ends the paging rather than asking for the same page again.
        const bool canContinue = more && nextAt_.isValid() && !nextId_.isEmpty();
        const Page page{ entriesFor(messages, w_.ui->getMessageModel()), total, canContinue, mayPin() };
        if (first) emit firstPage(page);
        else emit nextPage(page);
    });
    connect(w_.messages, &MessageController::searchAnswered, this, &HomePinSource::onSearchAnswer);

    // Asked too often for the moment: the open list asks for the page it waits for, once it may.
    connect(w_.messages, &MessageController::requestRefusedForNow, this,
            [this](quint32 responseMagic, const QString& channelId, int retryAfterSeconds) {
        if (responseMagic != MAGIC_PIN_LIST_RESPONSE || channelId != channel_) return;
        QTimer::singleShot(std::clamp(retryAfterSeconds, 1, 60) * 1000, this, [this] {
            if (!open_) return;
            if (std::exchange(pageAsked_, false)) loadMore();
            else open(words_);
        });
    });
}

bool HomePinSource::mayPin() const {
    return owner_ && owner_->can(ChannelAction::Pin);
}

void HomePinSource::open(const QString& words) {
    open_ = true;
    words_ = words;
    pageAsked_ = false;
    nextAt_ = QDateTime();
    nextId_.clear();
    searchRetry_->stop();
    if (!w_.socket->isConnected()) return;

    if (!words_.isEmpty()) {
        emit loading();
        requestSearch();
        return;
    }

    // Answers to a search asked before are no longer wanted.
    searchRequest_ = 0;
    w_.socket->sendSecureRequest(MAGIC_PIN_LIST, QJsonDocument(QJsonObject{ {"channelId", channel_} }).toJson(QJsonDocument::Compact));
}

void HomePinSource::loadMore() {
    if (!open_ || !w_.socket->isConnected()) return;
    if (!words_.isEmpty()) {
        if (!lastFound_.isEmpty()) requestSearch(lastFound_);
        return;
    }

    if (pageAsked_ || !nextAt_.isValid() || nextId_.isEmpty()) return;
    pageAsked_ = true;
    w_.socket->sendSecureRequest(MAGIC_PIN_LIST, QJsonDocument(QJsonObject{
        {"channelId", channel_},
        {"beforeAt", nextAt_.toUTC().toString(Qt::ISODateWithMs)},
        {"beforeId", nextId_},
    }).toJson(QJsonDocument::Compact));
}

MessageSource::Outcome HomePinSource::setPinned(const QString& messageId, bool pin) {
    if (!w_.socket->isConnected()) return {};
    w_.socket->sendSecureRequest(MAGIC_PIN_SET,
        QJsonDocument(QJsonObject{ {"messageId", messageId}, {"pinned", pin} }).toJson(QJsonDocument::Compact));
    return {};
}

void HomePinSource::jump(const QString& messageId) {
    w_.channels->jumpToMessage(messageId);
}

void HomePinSource::requestSearch(const QString& olderThan) {
    if (!w_.socket->isConnected()) return;
    const QString text = words_.left(search::kMaxQueryChars);
    if (text.isEmpty()) return;

    searchRequest_ = nextSearchRequest();
    QJsonObject req{
        {"requestId", searchRequest_},
        {"text", text},
        {"channelIds", QJsonArray{ channel_ }},
        {"pinned", true},
    };
    if (!olderThan.isEmpty()) req["olderThan"] = olderThan;
    searchAppends_ = !olderThan.isEmpty();
    w_.socket->sendSecureRequest(MAGIC_SEARCH, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void HomePinSource::onSearchAnswer(const QJsonObject& answer) {
    // Only answers to this list's latest search.
    if (searchRequest_ < kFirstSearchRequest || answer.value("requestId").toInt() != searchRequest_) return;
    if (!open_ || words_.isEmpty()) return;

    const QString error = answer.value("error").toString();
    if (error == QLatin1String("INDEXING")) {
        searchRetry_->start(1000);
        return;
    }
    if (error == QLatin1String("RATE_LIMITED")) {
        searchRetry_->start(std::clamp(answer.value("retryAfterSeconds").toInt(5), 1, 60) * 1000);
        return;
    }
    if (!error.isEmpty()) {
        emit firstPage(Page{ {}, 0, false, false });
        return;
    }

    QList<model::Message> found;
    for (const QJsonValue& v : answer.value("messages").toArray()) {
        const model::Message m = w_.messages->decryptForDisplay(model::Message::fromJsonObject(v.toObject()));
        // Only what is pinned here, whatever came back.
        if (m.channelId() == channel_ && m.pinned() && !m.deleted()) found.append(m);
    }
    if (!found.isEmpty()) lastFound_ = found.last().id();

    const bool more = answer.value("more").toBool() && !found.isEmpty();
    // A first page replaces the list; a later one, asked from its end, follows it.
    if (searchAppends_) emit nextPage(Page{ entriesFor(found, w_.ui->getMessageModel()), -1, more, mayPin() });
    else emit firstPage(Page{ entriesFor(found, w_.ui->getMessageModel()), static_cast<int>(answer.value("total").toDouble(found.size())), more, mayPin() });
}

QVector<PinsPanel::Entry> HomePinSource::entriesFor(const QList<model::Message>& messages, UiMessageModel* names) {
    UiMessageModel* model = names;
    QVector<PinsPanel::Entry> pins;
    pins.reserve(messages.size());
    for (const model::Message& m : messages) {
        // What someone blocked pinned or wrote is not shown here either.
        if (network::BlockedUsers::instance().isBlocked(m.userId())) continue;

        const QString text = MessageDocument::plainExcerpt(utils::cards::summary(m),
            [model](quint64 id) { return model->context()->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->context()->nameForChannelId(id); },
            [model](quint64 id) { return model->context()->nameForRoleId(id); });
        const QString author = m.username().isEmpty() ? model->context()->nameForUserId(m.userId()) : m.username();
        pins.append({ m.id(), QString(), QString(), author, m.timestamp(), text });
    }
    return pins;
}

}
