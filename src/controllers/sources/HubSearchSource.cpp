#include "HubSearchSource.h"

#include "src/controllers/hub/HubController.h"
#include "src/model/SearchText.h"
#include "src/content/MessageMarkup.h"

#include <QCoreApplication>
#include <QDateTime>

#include <algorithm>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }
}

HubSearchSource::HubSearchSource(HubController* hubs, QObject* parent) : SearchSource(parent), hubs_(hubs) {
    connect(hubs_, &HubController::searchChanged, this, [this] { refresh(); });
    // The host back: a search it could not answer goes again.
    connect(hubs_, &HubController::hostBack, this, [this](const QString& key) {
        if (active_ && waitingForHost_ && key == hubs_->openHub()) emit runAgain();
    });
}

QString HubSearchSource::placeKey() const {
    return QStringLiteral("hub:") + hubs_->openHub();
}

void HubSearchSource::loadMore() {
    if (active_) hubs_->loadMoreSearch();
}

QString HubSearchSource::searchText(const char* key) {
    return QCoreApplication::translate("SearchController", key);
}

QString HubSearchSource::placeholder() const {
    const Hub* h = hubs_->hub(hubs_->openHub());
    // One call: a name holding "%2" stays a name.
    return h ? text("placeholder.hubSearch").arg(h->name) : searchText("placeholder.searchServer");
}

utils::SearchNames HubSearchSource::names() const {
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

SearchSource::Offer HubSearchSource::offer() const {
    Offer o;
    o.keys = { QStringLiteral("from"), QStringLiteral("in"), QStringLiteral("has"), QStringLiteral("before"), QStringLiteral("after") };
    o.kinds = { QStringLiteral("link"), QStringLiteral("image"), QStringLiteral("file") };
    o.openChannel = hubs_->openChannel();
    o.openChannelDetail = text("hint.hubThisChannel");
    return o;
}

QString HubSearchSource::refusal(const utils::SearchQuery& query) const {
    // What a hub's host takes: one author, one channel, one kind; no mentions or pins (F6).
    const quint8 kinds = query.has;
    const int kindCount = ((kinds & model::search::HasLink) ? 1 : 0) + ((kinds & model::search::HasImage) ? 1 : 0)
                        + ((kinds & (model::search::HasFile | model::search::HasVideo)) ? 1 : 0);
    if (query.authorIds.size() > 1 || query.channelIds.size() > 1 || kindCount > 1 || !query.mentionIds.isEmpty() || query.pinned)
        return text("label.hubSearchOneEach");
    return requestFor(query).valid() ? QString() : text("label.hubSearchNeedsMore");
}

void HubSearchSource::run(const utils::SearchQuery& query) {
    const Hub* h = hubs_->hub(hubs_->openHub());
    if (!h) return;
    active_ = true;
    listed_.clear();
    roots_.clear();
    consumed_ = 0;
    // The host away: said at once, asked again when it is back.
    waitingForHost_ = !h->up;
    if (waitingForHost_) {
        hubs_->clearSearch();
        emit message(text("label.hubSearchOffline").arg(hubs_->hostName(*h)));
        return;
    }
    emit searching();
    hubs_->search(requestFor(query));
}

void HubSearchSource::stop() {
    if (!active_) return;
    active_ = false;
    waitingForHost_ = false;
    listed_.clear();
    roots_.clear();
    consumed_ = 0;
    hubs_->clearSearch();
}

hubwire::SearchRequest HubSearchSource::requestFor(const utils::SearchQuery& query) const {
    hubwire::SearchRequest request;
    request.text = query.text;
    request.channel = query.channelIds.value(0);
    if (!query.authorIds.isEmpty()) {
        const auto member = memberByNumber_.value(query.authorIds.first());
        request.authorFp = hubs_->wireFingerprint(member.first);
        request.authorId = member.second;
    }
    const quint8 kinds = query.has;
    request.has = (kinds & model::search::HasLink) ? QStringLiteral("link") : (kinds & model::search::HasImage) ? QStringLiteral("image")
                : (kinds & (model::search::HasFile | model::search::HasVideo)) ? QStringLiteral("file") : QString();
    request.after = query.afterMs.value_or(0);
    request.before = query.beforeMs.value_or(0);
    return request;
}

void HubSearchSource::refresh() {
    if (!active_) return;
    const HubController::SearchState& state = hubs_->searchState();
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h || !state.loaded) return;

    const auto words = [&](const QString& e) {
        return e == QLatin1String("HOST_OFFLINE") || e == QLatin1String("PEER_UNREACHABLE") ? text("label.hubSearchOffline").arg(hubs_->hostName(*h))
             : e == QLatin1String("RATE_LIMITED") ? text("label.hubSearchTooFast")
             : e == QLatin1String("DISCONNECTED") ? searchText("label.searchOffline")
                                                  : searchText("label.searchFailed");
    };
    // The host away: asked again by itself once it is back (review 8).
    if (state.error == QLatin1String("HOST_OFFLINE") || state.moreError == QLatin1String("HOST_OFFLINE")) waitingForHost_ = true;
    if (!state.error.isEmpty()) {
        emit message(words(state.error));
        return;
    }

    // Another page added to the ones listed, or the list anew.
    const bool append = consumed_ > 0 && state.found.size() >= consumed_ && state.found.first().post.postId == firstId_;
    if (!append) {
        listed_.clear();
        roots_.clear();
        consumed_ = 0;
        leftOut_ = 0;
    }
    QVector<SearchPanel::Result> results;
    for (int i = consumed_; i < state.found.size(); ++i) {
        const hubwire::Found& f = state.found[i];
        // Nothing someone blocked wrote (E5); the count says as much.
        if (hubs_->trust().blocked(key, f.post.authorFp, f.post.authorId)) {
            ++leftOut_;
            continue;
        }
        const Channel* c = hubs_->channel(key, f.channel);
        // The panel puts the channel's "#" before it; a reply: its channel and the thread it is in.
        const QString channel = c ? c->name : QString();
        const QString where = f.post.isReply() ? searchText("label.searchInThread").arg(channel, text("label.hubThread")) : channel;
        const Check check = hubs_->searchCheckOf(f.post.postId);
        const QString address = hubs_->trust().addressOf(key, f.post.authorFp, f.post.authorId);
        const Card* card = check == Check::Valid ? hubs_->card(key, f.post.authorFp, f.post.authorId) : nullptr;
        const QString author = card ? (card->displayName.isEmpty() ? card->username : card->displayName) : address;
        // Only verified words, mentions as names; one that fails says so, as its row does.
        const QString found = check == Check::Valid ? utils::MessageMarkup::body(hubs_->plainMentions(key, f.post.shownText())).left(kSearchExcerpt)
                                                    : hubs_->trust().quietLine(key, f.post.authorFp, f.post.authorId);
        results.append({ f.post.postId, f.channel, where, author,
                         QDateTime::fromMSecsSinceEpoch(f.post.stored > 0 ? f.post.stored : f.post.time).toUTC(), found });
        listed_.append(f.post.postId);
        if (!f.post.thread.isEmpty()) roots_.insert(f.post.postId, f.post.thread);
    }
    consumed_ = int(state.found.size());
    firstId_ = state.found.isEmpty() ? QString() : state.found.first().post.postId;
    emit found(results, std::max(0, state.total - leftOut_), state.more, append);
    // A later page that did not come: what was found stays, the reason beside its count (review 7).
    if (!state.moreError.isEmpty()) emit note(words(state.moreError));
}

}
