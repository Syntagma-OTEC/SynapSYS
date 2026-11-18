#include "SearchController.h"
#include "src/network/BlockedUsers.h"
#include "src/utils/CardText.h"

#include "src/controllers/ChannelController.h"
#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/model/SearchText.h"
#include "src/model/ThreadFromServer.h"
#include "src/shared/SecureProtocol.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/pages/ChatPage.h"

#include <QCoreApplication>
#include <QDate>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QLocale>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace synapsys::controller {

namespace {
    namespace search = synapsys::model::search;

    /** @brief How long typing has to pause before a search runs. */
    constexpr int kTypingPauseMs = 280;
    /** @brief Longest excerpt of a result, before it is cut to fit. */
    constexpr int kExcerptLength = 400;
    /** @brief The most suggestions listed at once. */
    constexpr int kMaxHints = 8;

    /** @brief A text of this controller, in the language chosen. */
    QString text(const char* key) { return QCoreApplication::translate("SearchController", key); }
}

SearchController::SearchController(ChatPage* page, UiController* uiController, MessageController* messageController,
                                   network::SocketManager* socketManager, session::ClientSession* session,
                                   ChannelController* channelController, QObject* parent)
    : QObject(parent), page_(page), uiController_(uiController), messageController_(messageController),
      socketManager_(socketManager), session_(session), channelController_(channelController),
      panel_(page->searchPanel()) {
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(kTypingPauseMs);
    connect(debounce_, &QTimer::timeout, this, [this] { run(); });

    retry_ = new QTimer(this);
    retry_->setSingleShot(true);
    connect(retry_, &QTimer::timeout, this, [this] { run(true); });
}

void SearchController::connectSignals() {
    connect(page_->button(ChatPage::RightPanel::Search), &QToolButton::clicked, this, [this] {
        // A hub channel's search is its own (HubUiController, 17h-fix).
        if (page_->isHubShown()) return;
        if (page_->isShown(ChatPage::RightPanel::Search)) close();
        else open();
    });

    connect(panel_, &SearchPanel::queryEdited, this, &SearchController::edited);
    connect(panel_, &SearchPanel::submitted, this, [this] { debounce_->stop(); run(); });
    connect(panel_, &SearchPanel::closeRequested, this, &SearchController::close);
    connect(panel_, &SearchPanel::hintChosen, this, &SearchController::chooseHint);
    connect(panel_, &SearchPanel::resultActivated, this, &SearchController::activate);
    connect(panel_, &SearchPanel::moreWanted, this, &SearchController::loadMore);

    connect(messageController_, &MessageController::searchAnswered, this, &SearchController::onAnswer);

    // A conversation is searched in itself, the server everywhere at once:
    // moving between channels keeps what was found, moving to or from a
    // conversation, or between two, looks again.
    auto placeChanged = [this] {
        if (!page_->isShown(ChatPage::RightPanel::Search)) return;

        updatePlaceholder();
        const QString peer = openPeer();
        if (peer != conversationWordsPeer_) {
            conversationWords_.clear();
            conversationWordsPeer_ = peer;
        }

        if (!shownKey_.isEmpty() && shownKey_.section(QLatin1Char('\n'), 0, 0) != peer) run(true);
    };
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, placeChanged);
    connect(session_, &session::ClientSession::currentChannelChanged, this, placeChanged);
    connect(session_, &session::ClientSession::cleared, this, &SearchController::close);
}

QString SearchController::openPeer() const {
    return session_->currentDmPeerId();
}

void SearchController::open() {
    page_->show(ChatPage::RightPanel::Search, true);
    updatePlaceholder();

    QLineEdit* field = panel_->field();
    field->setFocus(Qt::ShortcutFocusReason);
    field->selectAll();
    if (field->text().trimmed().isEmpty()) edited();
}

void SearchController::close() {
    debounce_->stop();
    retry_->stop();
    ++requestId_;   // anything still on its way is no longer wanted
    page_->show(ChatPage::RightPanel::Search, false);
}

void SearchController::updatePlaceholder() {
    const QString peer = openPeer();
    panel_->field()->setPlaceholderText(peer.isEmpty()
        ? text("placeholder.searchServer")
        : text("placeholder.searchConversation").arg(uiController_->getMessageModel()->nameForUserId(peer.toULongLong())));
}

utils::SearchNames SearchController::names() const {
    utils::SearchNames n;
    UiMessageModel* model = uiController_->getMessageModel();
    const QString peer = openPeer();

    if (!peer.isEmpty()) {
        // Two people can have written in a conversation.
        const quint64 me = static_cast<quint64>(session_->user().userId());
        n.members.append({ me, session_->user().username() });
        n.members.append({ peer.toULongLong(), model->nameForUserId(peer.toULongLong()) });
        return n;
    }

    for (auto it = model->userNames().constBegin(); it != model->userNames().constEnd(); ++it)
        n.members.append({ it.key(), it.value() });
    for (auto it = model->channelNames().constBegin(); it != model->channelNames().constEnd(); ++it)
        n.channels.append({ it.key(), it.value() });
    return n;
}

QVector<SearchPanel::Hint> SearchController::hintsFor(const utils::TypedFilter& typed) const {
    QVector<SearchPanel::Hint> hints;

    if (typed.key.isEmpty()) {
        const bool conversation = inConversation();
        const QVector<QPair<QString, const char*>> keys = {
            { QStringLiteral("from"),     "hint.fromDetail" },
            { QStringLiteral("mentions"), "hint.mentionsDetail" },
            { QStringLiteral("in"),       "hint.inDetail" },
            { QStringLiteral("has"),      "hint.hasDetail" },
            { QStringLiteral("pinned"),   "hint.pinnedDetail" },
            { QStringLiteral("before"),   "hint.beforeDetail" },
            { QStringLiteral("after"),    "hint.afterDetail" },
            { QStringLiteral("during"),   "hint.duringDetail" },
        };

        for (const auto& [key, detail] : keys) {
            if (conversation && key == QLatin1String("in")) continue;   // a conversation is one place
            if (!key.startsWith(typed.value, Qt::CaseInsensitive)) continue;
            hints.append({ key, QString(), key + QLatin1Char(':'), text(detail) });
        }

        return hints;
    }

    auto offer = [&](const QString& value, const QString& detail) {
        if (hints.size() < kMaxHints) hints.append({ typed.key, value, value, detail });
    };

    if (typed.key == QLatin1String("from") || typed.key == QLatin1String("mentions")) {
        // Those matching the prefix first, then only the few shown put in
        // order: this runs per keystroke over a roster that may be thousands.
        QVector<QPair<quint64, QString>> members;
        for (const auto& member : names().members)
            if (member.second.startsWith(typed.value, Qt::CaseInsensitive)) members.append(member);

        const auto shown = members.begin() + std::min<qsizetype>(members.size(), kMaxHints);
        std::partial_sort(members.begin(), shown, members.end(), [](const auto& a, const auto& b) {
            return a.second.compare(b.second, Qt::CaseInsensitive) < 0;
        });
        for (auto it = members.begin(); it != shown; ++it) offer(it->second, QString());
    } else if (typed.key == QLatin1String("in")) {
        QString wanted = typed.value;
        if (wanted.startsWith(QLatin1Char('#'))) wanted.remove(0, 1);

        QVector<QPair<QString, QString>> channels;
        for (const auto& channel : names().channels)
            if (channel.second.startsWith(wanted, Qt::CaseInsensitive)) channels.append(channel);

        const auto shown = channels.begin() + std::min<qsizetype>(channels.size(), kMaxHints);
        std::partial_sort(channels.begin(), shown, channels.end(), [](const auto& a, const auto& b) {
            return a.second.compare(b.second, Qt::CaseInsensitive) < 0;
        });
        for (auto it = channels.begin(); it != shown; ++it) offer(it->second, QStringLiteral("#"));
    } else if (typed.key == QLatin1String("has")) {
        const QVector<QPair<QString, const char*>> kinds = {
            { QStringLiteral("link"), "hint.hasLink" }, { QStringLiteral("image"), "hint.hasImage" },
            { QStringLiteral("file"), "hint.hasFile" }, { QStringLiteral("video"), "hint.hasVideo" },
        };

        for (const auto& [value, detail] : kinds)
            if (value.startsWith(typed.value, Qt::CaseInsensitive)) offer(value, text(detail));
    } else if (typed.key == QLatin1String("pinned")) {
        for (const QString& value : { QStringLiteral("yes"), QStringLiteral("no") })
            if (value.startsWith(typed.value, Qt::CaseInsensitive)) offer(value, QString());
    } else {
        const QDate today = QDate::currentDate();
        for (const auto& [day, detail] : { std::pair{ today, "hint.today" }, std::pair{ today.addDays(-1), "hint.yesterday" } }) {
            const QString value = day.toString(Qt::ISODate);
            if (value.startsWith(typed.value)) offer(value, text(detail));
        }
    }

    return hints;
}

void SearchController::edited() {
    QLineEdit* field = panel_->field();
    const QString input = field->text();
    const auto typed = utils::typedFilterAt(input, field->cursorPosition());

    // Finishing a filter: what can follow, rather than a search for half of it.
    if (typed && !typed->key.isEmpty()) {
        const auto hints = hintsFor(*typed);
        const bool done = hints.size() == 1 && hints.first().value.compare(typed->value, Qt::CaseInsensitive) == 0;
        if (!hints.isEmpty() && !done) {
            debounce_->stop();
            shownKey_.clear();
            panel_->showHints(hints);
            return;
        }
    }

    // Nothing typed yet: what it can be narrowed by.
    if (input.trimmed().isEmpty()) {
        debounce_->stop();
        retry_->stop();
        ++requestId_;
        shownKey_.clear();
        panel_->showHints(hintsFor(utils::TypedFilter{}));
        return;
    }

    debounce_->start();
}

void SearchController::run(bool force) {
    retry_->stop();

    const QString input = panel_->field()->text();
    const QString peer = openPeer();
    const QString key = peer + QLatin1Char('\n') + input.simplified();
    if (!force && key == shownKey_) return;

    utils::SearchQuery query = utils::parseSearchQuery(input, names());
    if (!query.problems.isEmpty()) {
        shownKey_.clear();
        panel_->setMessage(text("label.searchUnknownFilter").arg(query.problems.join(QStringLiteral(", "))));
        return;
    }

    if (query.isEmpty()) {
        shownKey_.clear();
        panel_->showHints(hintsFor(utils::TypedFilter{}));
        return;
    }

    shownKey_ = key;
    query_ = query;

    if (!peer.isEmpty()) {
        runInConversation(query);
        return;
    }

    appending_ = false;
    ask(QString());
}

void SearchController::ask(const QString& olderThan) {
    if (!socketManager_->isConnected()) {
        panel_->setMessage(text("label.searchOffline"));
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
    if (olderThan.isEmpty()) panel_->setSearching();

    socketManager_->sendSecureRequest(MAGIC_SEARCH, QJsonDocument(req).toJson(QJsonDocument::Compact));
}

void SearchController::onAnswer(const QJsonObject& answer) {
    // Only the latest: an answer to what was typed before is no longer the question.
    if (answer.contains("requestId") && answer.value("requestId").toInt() != requestId_) return;
    if (!page_->isShown(ChatPage::RightPanel::Search) || shownKey_.isEmpty() || inConversation()) return;

    const QString error = answer.value("error").toString();
    if (error == QLatin1String("INDEXING")) {
        panel_->setMessage(text("label.searchIndexing").arg(answer.value("progress").toInt()));
        retry_->start(1000);
        return;
    }

    if (error == QLatin1String("RATE_LIMITED")) {
        const int seconds = std::clamp(answer.value("retryAfterSeconds").toInt(5), 1, 60);
        panel_->setMessage(text("label.searchTooFast").arg(seconds));
        retry_->start(seconds * 1000);
        return;
    }

    if (!error.isEmpty()) {
        panel_->setMessage(text("label.searchFailed"));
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

    UiMessageModel* model = uiController_->getMessageModel();
    QVector<SearchPanel::Result> results;
    qint64 leftOut = 0;
    for (const QJsonValue& v : answer.value("messages").toArray()) {
        const model::Message found = model::Message::fromJsonObject(v.toObject());

        // Nothing someone blocked wrote, nor what it was about; the count says as much.
        if (synapsys::network::BlockedUsers::instance().isBlocked(found.userId())) {
            ++leftOut;
            continue;
        }

        const model::Message m = messageController_->decryptForDisplay(found);
        const QString excerpt = MessageDocument::plainExcerpt(synapsys::utils::cards::summary(m),
            [model](quint64 id) { return model->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->nameForChannelId(id); },
            [model](quint64 id) { return model->nameForRoleId(id); });
        const QString author = m.username().isEmpty() ? model->nameForUserId(m.userId()) : m.username();

        // In a thread: its channel, and the thread's name after it.
        const auto thread = resultThreads_.constFind(m.channelId());
        const QString where = thread == resultThreads_.constEnd()
            ? model->nameForChannelId(m.channelId().toULongLong())
            : text("label.searchInThread").arg(model->nameForChannelId(thread->channelId), thread->name);

        results.append({ m.id(), m.channelId(), where, author, m.timestamp(), excerpt });
    }

    const qint64 total = std::max<qint64>(0, static_cast<qint64>(answer.value("total").toDouble()) - leftOut);
    panel_->setResults(results, total, answer.value("more").toBool(),
                       appending_, search::terms(query_.text));
    appending_ = false;
}

void SearchController::runInConversation(const utils::SearchQuery& query) {
    const QString peer = openPeer();
    if (peer != conversationWordsPeer_) {
        conversationWords_.clear();
        conversationWordsPeer_ = peer;
    }

    const QVector<search::Term> terms = search::terms(query.text);
    UiMessageModel* model = uiController_->getMessageModel();
    const QList<model::Message>& messages = model->messages();

    conversationFound_.clear();
    conversationShown_ = 0;
    QSet<QString> seen;
    for (int i = static_cast<int>(messages.size()) - 1; i >= 0; --i) {
        const model::Message& m = messages.at(i);
        if (m.deleted() || !m.kind().isEmpty() || UiMessageModel::isDivider(m)) continue;
        if (!query.authorIds.isEmpty() && !query.authorIds.contains(m.userId())) continue;
        if (query.pinned && m.pinned() != *query.pinned) continue;

        const qint64 at = m.timestamp().toMSecsSinceEpoch();
        if ((query.afterMs && at <= *query.afterMs) || (query.beforeMs && at >= *query.beforeMs)) continue;

        // Split once per message, again only once it is edited.
        seen.insert(m.id());
        auto it = conversationWords_.find(m.id());
        if (it == conversationWords_.end() || it->content != m.content()) {
            const search::Searchable s = search::searchable(m.content());
            it = conversationWords_.insert(m.id(), Words{ m.content(), search::words(s.text), s.has, s.mentions });
        }

        const Words& w = *it;
        if ((w.has & query.has) != query.has) continue;

        if (!query.mentionIds.isEmpty()
            && std::none_of(query.mentionIds.cbegin(), query.mentionIds.cend(),
                            [&](quint64 id) { return w.mentions.contains(id); }))
            continue;

        const bool all = std::all_of(terms.cbegin(), terms.cend(), [&](const search::Term& t) {
            if (t.exact) return w.words.contains(t.word);
            return std::any_of(w.words.cbegin(), w.words.cend(), [&](const QString& word) { return word.startsWith(t.word); });
        });
        if (!all) continue;

        const QString excerpt = MessageDocument::plainExcerpt(m.content(),
            [model](quint64 id) { return model->nameForUserId(id); }, kExcerptLength,
            [model](quint64 id) { return model->nameForChannelId(id); },
            [model](quint64 id) { return model->nameForRoleId(id); });
        conversationFound_.append({ m.id(), QString(), QString(), m.username(), m.timestamp(), excerpt });
    }

    // Forgotten once gone from the conversation.
    for (auto it = conversationWords_.begin(); it != conversationWords_.end();)
        it = seen.contains(it.key()) ? std::next(it) : conversationWords_.erase(it);

    const int page = std::min<int>(search::kPageSize, conversationFound_.size());
    conversationShown_ = page;
    panel_->setResults(conversationFound_.mid(0, page), conversationFound_.size(),
                       conversationFound_.size() > page, false, terms);
}

void SearchController::loadMore() {
    if (inConversation()) {
        const int page = std::min<int>(search::kPageSize, conversationFound_.size() - conversationShown_);
        if (page <= 0) return;

        const auto next = conversationFound_.mid(conversationShown_, page);
        conversationShown_ += page;
        panel_->setResults(next, conversationFound_.size(), conversationShown_ < conversationFound_.size(), true,
                           search::terms(query_.text));
        return;
    }

    if (panel_->results().isEmpty() || shownKey_.isEmpty()) return;

    appending_ = true;
    ask(panel_->results().last().messageId);
}

void SearchController::chooseHint(int index) {
    if (index < 0 || index >= panel_->hints().size()) return;

    const SearchPanel::Hint hint = panel_->hints().at(index);
    QLineEdit* field = panel_->field();
    const auto typed = utils::typedFilterAt(field->text(), field->cursorPosition());
    const utils::TypedFilter at = typed.value_or(utils::TypedFilter{ QString(), QString(), field->cursorPosition(),
                                                                     field->cursorPosition() });

    int cursor = 0;
    field->setText(utils::completeTypedFilter(field->text(), at, hint.key, hint.value, &cursor));
    field->setCursorPosition(cursor);
    field->setFocus();

    if (hint.value.isEmpty()) {
        edited();   // the key is in: now its values
        return;
    }

    debounce_->stop();
    run();
}

void SearchController::activate(int index) {
    if (index < 0 || index >= panel_->results().size()) return;

    const SearchPanel::Result& r = panel_->results().at(index);
    if (r.channelId.isEmpty()) channelController_->jumpToMessage(r.messageId);
    else if (const auto thread = resultThreads_.constFind(r.channelId); thread != resultThreads_.constEnd())
        emit threadMessageRequested(*thread, r.messageId);
    else channelController_->openMessage(r.channelId, r.messageId);
}

}
