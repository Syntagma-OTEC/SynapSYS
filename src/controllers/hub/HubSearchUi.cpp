/**
 * @file HubSearchUi.cpp
 * @brief Implementation of HubSearchUi.h.
 * @author SashexSRB
 */

#include "HubSearchUi.h"

#include "src/controllers/hub/HubController.h"
#include "src/model/SearchText.h"
#include "src/utils/MessageMarkup.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QLineEdit>
#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }

    /** @brief The local search's own words, shared rather than said twice. */
    QString searchText(const char* key) { return QCoreApplication::translate("SearchController", key); }

    /** @brief How long typing pauses before a search goes, as the local search waits. */
    constexpr int kTypingPauseMs = 280;

    /** @brief Suggestions listed at most. */
    constexpr int kMaxHints = 8;

    /** @brief A result's words, at most. */
    constexpr int kExcerptLength = 400;
}

HubSearchUi::HubSearchUi(HubController* hubs, SearchPanel* panel, QObject* parent) : QObject(parent), hubs_(hubs), panel_(panel) {
    debounce_ = new QTimer(this);
    debounce_->setSingleShot(true);
    debounce_->setInterval(kTypingPauseMs);
    connect(debounce_, &QTimer::timeout, this, [this] { run(false); });
}

void HubSearchUi::connectSignals() {
    connect(panel_, &SearchPanel::queryEdited, this, &HubSearchUi::edited);
    connect(panel_, &SearchPanel::submitted, this, [this] {
        debounce_->stop();
        run(false);
    });
    connect(panel_, &SearchPanel::closeRequested, this, &HubSearchUi::closeRequested);
    connect(panel_, &SearchPanel::hintChosen, this, &HubSearchUi::chooseHint);
    connect(panel_, &SearchPanel::resultActivated, this, &HubSearchUi::activate);
    connect(panel_, &SearchPanel::moreWanted, hubs_, &HubController::loadMoreSearch);
    // Bound to the panel: at teardown HubController still speaks (the connection ends) after the page's widgets went.
    connect(hubs_, &HubController::searchChanged, panel_, [this] { refresh(); });

    // The host back: a search it could not answer goes again.
    connect(hubs_, &HubController::hostBack, panel_, [this](const QString& key) {
        if (shown_ && key == hubs_->openHub() && waitingForHost_) run(true);
    });
    // Another hub opened: its own search.
    connect(hubs_, &HubController::postsChanged, panel_, [this] {
        if (shown_ && !shownKey_.isEmpty() && !shownKey_.startsWith(hubs_->openHub() + QLatin1Char('\n'))) run(true);
    });
}

void HubSearchUi::setShown(bool shown) {
    if (shown == shown_) return;
    shown_ = shown;
    if (!shown) {
        debounce_->stop();
        shownKey_.clear();
        listed_.clear();
        consumed_ = 0;
        hubs_->clearSearch();
        return;
    }
    updatePlaceholder();
    QLineEdit* field = panel_->field();
    field->setFocus(Qt::ShortcutFocusReason);
    field->selectAll();
    if (field->text().trimmed().isEmpty()) edited();
    else run(true);
}

void HubSearchUi::runNow() {
    debounce_->stop();
    run(true);
}

void HubSearchUi::updatePlaceholder() {
    const Hub* h = hubs_->hub(hubs_->openHub());
    // One call: a name holding "%2" stays a name.
    panel_->field()->setPlaceholderText(h ? text("placeholder.hubSearch").arg(h->name) : searchText("placeholder.searchServer"));
}

utils::SearchNames HubSearchUi::names() const {
    utils::SearchNames n;
    memberByNumber_.clear();
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return n;

    // The members whose card verifies, by the name this client shows (others with their server).
    quint64 number = 0;
    for (const QString& mk : hubs_->members(key).order) {
        const int slash = mk.indexOf(QLatin1Char('/'));
        const QString fp = mk.left(slash), id = mk.mid(slash + 1);
        const Card* c = hubs_->card(key, fp, id);
        if (!c) continue;
        ++number;
        memberByNumber_.insert(number, qMakePair(fp, id));
        n.members.append({ number, fp.isEmpty() ? c->username : c->username + QLatin1Char('@') + hubs_->serverName(key, fp) });
    }
    for (const Channel& c : h->channels) n.channels.append({ c.id, c.name });
    return n;
}

QVector<SearchPanel::Hint> HubSearchUi::hintsFor(const utils::TypedFilter& typed) const {
    QVector<SearchPanel::Hint> hints;

    // The filters a hub's host takes (F6): one author, one channel, one kind, a time.
    if (typed.key.isEmpty()) {
        const QVector<QPair<QString, const char*>> keys = {
            { QStringLiteral("from"), "hint.fromDetail" }, { QStringLiteral("in"), "hint.inDetail" },
            { QStringLiteral("has"), "hint.hasDetail" },   { QStringLiteral("before"), "hint.beforeDetail" },
            { QStringLiteral("after"), "hint.afterDetail" },
        };
        for (const auto& [key, detail] : keys)
            if (key.startsWith(typed.value, Qt::CaseInsensitive)) hints.append({ key, QString(), key + QLatin1Char(':'), searchText(detail) });
        return hints;
    }

    auto offer = [&](const QString& value, const QString& detail) {
        if (hints.size() < kMaxHints) hints.append({ typed.key, value, value, detail });
    };
    const utils::SearchNames n = names();
    if (typed.key == QLatin1String("from")) {
        QVector<QPair<quint64, QString>> members;
        for (const auto& m : n.members)
            if (m.second.startsWith(typed.value, Qt::CaseInsensitive)) members.append(m);
        const auto shown = members.begin() + std::min<qsizetype>(members.size(), kMaxHints);
        std::partial_sort(members.begin(), shown, members.end(), [](const auto& a, const auto& b) {
            return a.second.compare(b.second, Qt::CaseInsensitive) < 0;
        });
        for (auto it = members.begin(); it != shown; ++it) offer(it->second, QString());
    } else if (typed.key == QLatin1String("in")) {
        QString wanted = typed.value;
        if (wanted.startsWith(QLatin1Char('#'))) wanted.remove(0, 1);
        // This channel first ("this channel"), then the rest of the hub's.
        const QString open = hubs_->openChannel();
        for (const auto& c : n.channels)
            if (c.first == open && c.second.startsWith(wanted, Qt::CaseInsensitive)) offer(c.second, text("hint.hubThisChannel"));
        for (const auto& c : n.channels)
            if (c.first != open && c.second.startsWith(wanted, Qt::CaseInsensitive)) offer(c.second, QStringLiteral("#"));
    } else if (typed.key == QLatin1String("has")) {
        const QVector<QPair<QString, const char*>> kinds = {
            { QStringLiteral("link"), "hint.hasLink" }, { QStringLiteral("image"), "hint.hasImage" }, { QStringLiteral("file"), "hint.hasFile" },
        };
        for (const auto& [value, detail] : kinds)
            if (value.startsWith(typed.value, Qt::CaseInsensitive)) offer(value, searchText(detail));
    } else {
        const QDate today = QDate::currentDate();
        for (const auto& [day, detail] : { std::pair{ today, "hint.today" }, std::pair{ today.addDays(-1), "hint.yesterday" } }) {
            const QString value = day.toString(Qt::ISODate);
            if (value.startsWith(typed.value)) offer(value, searchText(detail));
        }
    }
    return hints;
}

void HubSearchUi::edited() {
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
        shownKey_.clear();
        hubs_->clearSearch();
        panel_->showHints(hintsFor(utils::TypedFilter{}));
        return;
    }
    debounce_->start();
}

void HubSearchUi::chooseHint(int index) {
    if (index < 0 || index >= panel_->hints().size()) return;
    const SearchPanel::Hint hint = panel_->hints().at(index);
    QLineEdit* field = panel_->field();
    const auto typed = utils::typedFilterAt(field->text(), field->cursorPosition());
    const utils::TypedFilter at = typed.value_or(utils::TypedFilter{ QString(), QString(), field->cursorPosition(), field->cursorPosition() });

    int cursor = 0;
    field->setText(utils::completeTypedFilter(field->text(), at, hint.key, hint.value, &cursor));
    field->setCursorPosition(cursor);
    field->setFocus();
    if (hint.value.isEmpty()) {
        edited();   // the key is in: now its values
        return;
    }
    debounce_->stop();
    run(false);
}

void HubSearchUi::run(bool force) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    const QString input = panel_->field()->text();
    const QString shown = key + QLatin1Char('\n') + input.simplified();
    if (!force && shown == shownKey_) return;

    const utils::SearchQuery query = utils::parseSearchQuery(input, names());
    if (!query.problems.isEmpty()) {
        shownKey_.clear();
        panel_->setMessage(searchText("label.searchUnknownFilter").arg(query.problems.join(QStringLiteral(", "))));
        return;
    }
    if (query.isEmpty()) {
        shownKey_.clear();
        hubs_->clearSearch();
        panel_->showHints(hintsFor(utils::TypedFilter{}));
        return;
    }

    // What a hub's host takes: one author, one channel, one kind; no mentions or pins (F6).
    const quint8 kinds = query.has;
    const int kindCount = ((kinds & model::search::HasLink) ? 1 : 0) + ((kinds & model::search::HasImage) ? 1 : 0)
                        + ((kinds & (model::search::HasFile | model::search::HasVideo)) ? 1 : 0);
    if (query.authorIds.size() > 1 || query.channelIds.size() > 1 || kindCount > 1 || !query.mentionIds.isEmpty() || query.pinned) {
        shownKey_.clear();
        panel_->setMessage(text("label.hubSearchOneEach"));
        return;
    }

    SearchRequest request;
    request.text = query.text;
    request.channel = query.channelIds.value(0);
    if (!query.authorIds.isEmpty()) {
        const auto member = memberByNumber_.value(query.authorIds.first());
        request.authorFp = hubs_->wireFingerprint(member.first);
        request.authorId = member.second;
    }
    request.has = (kinds & model::search::HasLink) ? QStringLiteral("link") : (kinds & model::search::HasImage) ? QStringLiteral("image")
                : (kinds & (model::search::HasFile | model::search::HasVideo)) ? QStringLiteral("file") : QString();
    request.after = query.afterMs.value_or(0);
    request.before = query.beforeMs.value_or(0);
    if (!request.valid()) {
        shownKey_.clear();
        panel_->setMessage(text("label.hubSearchNeedsMore"));
        return;
    }

    shownKey_ = shown;
    words_ = query.text;
    listed_.clear();
    consumed_ = 0;
    // The host away: said at once, asked again when it is back.
    waitingForHost_ = false;
    if (!h->up) {
        waitingForHost_ = true;
        hubs_->clearSearch();
        panel_->setMessage(text("label.hubSearchOffline").arg(hubs_->hostName(*h)));
        return;
    }
    panel_->setSearching();
    hubs_->search(request);
}

void HubSearchUi::refresh() {
    if (!panel_ || !shown_ || shownKey_.isEmpty()) return;
    const HubController::SearchState& state = hubs_->searchState();
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    if (!state.loaded) return;

    const auto words = [&](const QString& e) {
        return e == QLatin1String("HOST_OFFLINE") || e == QLatin1String("PEER_UNREACHABLE") ? text("label.hubSearchOffline").arg(hubs_->hostName(*h))
             : e == QLatin1String("RATE_LIMITED") ? text("label.hubSearchTooFast")
             : e == QLatin1String("DISCONNECTED") ? searchText("label.searchOffline")
                                                  : searchText("label.searchFailed");
    };
    // The host away: asked again by itself once it is back (review 8).
    if (state.error == QLatin1String("HOST_OFFLINE") || state.moreError == QLatin1String("HOST_OFFLINE")) waitingForHost_ = true;
    if (!state.error.isEmpty()) {
        panel_->setMessage(words(state.error));
        return;
    }

    // Another page added to the ones listed, or the list anew.
    const bool append = consumed_ > 0 && state.found.size() >= consumed_ && state.found.first().post.postId == firstId_;
    if (!append) {
        listed_.clear();
        consumed_ = 0;
        leftOut_ = 0;
    }
    QVector<SearchPanel::Result> results;
    for (int i = consumed_; i < state.found.size(); ++i) {
        const Found& f = state.found[i];
        // Nothing someone blocked wrote (E5); the count says as much.
        if (blocked_ && blocked_(f.post.authorFp, f.post.authorId)) {
            ++leftOut_;
            continue;
        }
        const Channel* c = hubs_->channel(key, f.channel);
        // The panel puts the channel's "#" before it.
        const QString channel = c ? c->name : QString();
        // A reply: its channel and the thread it is in.
        const QString where = f.post.isReply() ? searchText("label.searchInThread").arg(channel, text("label.hubThread")) : channel;
        const Check check = hubs_->searchCheckOf(f.post.postId);
        const QString address = address_ ? address_(f.post.authorFp, f.post.authorId) : f.post.authorId;
        const Card* card = check == Check::Valid ? hubs_->card(key, f.post.authorFp, f.post.authorId) : nullptr;
        const QString author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : address;
        // Only verified words, mentions as names (17h-fix); one that fails says so, as its row does.
        const QString words = check == Check::Valid ? utils::MessageMarkup::body(plainMentions(key, f.post.shownText())).left(kExcerptLength)
                                                    : text("label.hubQuietRow").arg(address);
        results.append({ f.post.postId, f.channel, where, author, QDateTime::fromMSecsSinceEpoch(f.post.stored > 0 ? f.post.stored : f.post.time).toUTC(),
                         words });
        listed_.append(f);
    }
    consumed_ = int(state.found.size());
    firstId_ = state.found.isEmpty() ? QString() : state.found.first().post.postId;
    panel_->setResults(results, std::max(0, state.total - leftOut_), state.more, append, model::search::terms(words_));
    // A later page that did not come: what was found stays, the reason beside its count (review 7).
    if (!state.moreError.isEmpty()) panel_->setNote(words(state.moreError));
}

QString HubSearchUi::plainMentions(const QString& key, const QString& words) const {
    // As the hub's own excerpts show them: "@name" (another server's person "@name@alias"), "#channel"; what is not known
    // here as the words a linked server's unknown token gets.
    const QString own = hubs_->ownFingerprint();
    return mapMentions(words, [&](const QString& wireFp, const QString& userId) -> QString {
        const QString fp = wireFp == own ? QString() : wireFp;
        const Card* c = hubs_->card(key, fp, userId);
        if (!c || c->username.isEmpty()) return QCoreApplication::translate("DmMessageController", "label.remoteMention");
        return QLatin1Char('@') + (fp.isEmpty() ? c->username : c->username + QLatin1Char('@') + hubs_->serverName(key, fp));
    }, [&](const QString& channelId) -> QString {
        const Channel* ch = hubs_->channel(key, channelId);
        return ch ? QLatin1Char('#') + ch->name : QCoreApplication::translate("DmMessageController", "label.remoteChannel");
    });
}

void HubSearchUi::activate(int index) {
    if (index < 0 || index >= listed_.size()) return;
    const Found& f = listed_[index];
    emit openRequested(f.channel, f.post.postId, f.post.thread);
}

}
