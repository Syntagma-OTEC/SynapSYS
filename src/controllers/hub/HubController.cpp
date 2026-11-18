/**
 * @file HubController.cpp
 * @brief Implementation of HubController.h.
 * @author SashexSRB
 */

#include "HubController.h"

#include "src/controllers/hub/HubStore.h"
#include "src/model/User.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/shared/SecureProtocol.h"
#include "src/utils/AvatarStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTimer>

#include <sodium.h>

#include <algorithm>
#include <utility>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    /** @brief Pictures asked for at a time, and per hub opened. */
    constexpr int kPicturesInFlight = 6;
    constexpr int kPicturesPerHub = 400;

    bool ok(const QJsonObject& obj) { return obj.value(QLatin1String("status")).toString() == QLatin1String("success")
                                          || obj.value(QLatin1String("status")).toString() == QLatin1String("stored")
                                          || obj.value(QLatin1String("status")).toString() == QLatin1String("queued")
                                          || obj.value(QLatin1String("status")).toString() == QLatin1String("joined"); }

    const HubController::MembersState& noMembers() {
        static const HubController::MembersState none;
        return none;
    }

    qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }
}

HubController::HubController(QObject* parent) : QObject(parent) {
    saveTimer_ = new QTimer(this);
    saveTimer_->setSingleShot(true);
    saveTimer_->setInterval(1000);
    connect(saveTimer_, &QTimer::timeout, this, &HubController::save);

    // A waiting act's seven days run out here too, should the server's word never come.
    expiryTimer_ = new QTimer(this);
    expiryTimer_->setInterval(60 * 60 * 1000);
    connect(expiryTimer_, &QTimer::timeout, this, &HubController::expireOld);

    // Bulk removals of the open hub (protocol 69 "reload"): a burst of them asks again once.
    reloadTimer_ = new QTimer(this);
    reloadTimer_->setSingleShot(true);
    reloadTimer_->setInterval(200);
    connect(reloadTimer_, &QTimer::timeout, this, &HubController::reloadHeld);
}

void HubController::send(quint32 magic, const QJsonObject& body) {
    if (send_) send_(magic, body);
}

QString HubController::ownFingerprint() const {
    return identity_.serverKey ? network::peer::fingerprintOf(identity_.serverKey()) : QString();
}

QString HubController::ownOrFp(const QString& fp) const {
    return !fp.isEmpty() && fp == ownFingerprint() ? QString() : fp;
}

// --- What the server says ------------------------------------------------------------------------------------

void HubController::onFrame(quint32 magic, const QJsonObject& obj) {
    switch (magic) {
        case MAGIC_HUB_LIST_RESPONSE:    onList(obj); break;
        case MAGIC_HUB_CHANGED:          refresh(); break;
        case MAGIC_HUB_HISTORY_RESPONSE: onHistory(obj); break;
        case MAGIC_HUB_MEMBERS_RESPONSE: onMembers(obj); break;
        case MAGIC_HUB_OP_RESPONSE:      onOpAnswer(obj); break;
        case MAGIC_HUB_OP_STATE:         onOpState(obj); break;
        case MAGIC_HUB_EVENT:            onEvent(obj); break;
        case MAGIC_HUB_AVATAR_RESPONSE:  onAvatar(obj); break;
        case MAGIC_HUB_PINS_RESPONSE:    onPins(obj); break;
        case MAGIC_HUB_THREADS_RESPONSE: onThreads(obj); break;
        case MAGIC_HUB_OUT:              onOut(obj); break;
        case MAGIC_HUB_SEARCH_RESPONSE:  onSearch(obj); break;
        case MAGIC_HUB_MOVED:            onMoved(obj); break;
        case MAGIC_HUB_CHANNEL_RESPONSE:
            // The host's operator's own change from the Hubs list (C6): said to the pop-up, the list follows.
            emit channelAnswered(ok(obj) ? QString() : errorWord(obj.value(QLatin1String("error"))));
            refresh();
            break;
        case MAGIC_HUB_JOIN_RESPONSE: {
            const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
            if (!ok(obj)) emit joinFailed(key, errorWord(obj.value(QLatin1String("error"))));
            refresh();
            break;
        }
        case MAGIC_HUB_LEAVE_RESPONSE:   refresh(); break;
        case MAGIC_HUB_UNSEND_RESPONSE: {
            // Taken off the queue: gone. NOT_FOUND: it left already, and its state comes.
            const QString opId = obj.value(QLatin1String("opId")).toString();
            if (!ok(obj)) break;
            for (int i = 0; i < waiting_.size(); ++i)
                if (waiting_[i].opId == opId) {
                    waiting_.removeAt(i);
                    saveSoon();
                    emit waitingChanged();
                    break;
                }
            break;
        }
        default: break;
    }
}

void HubController::onConnected() {
    connected_ = true;
    listPending_ = false;
    loadStore();
    refresh();
    sendUnsends();

    // Acts that were on their way when the connection went: sent again, as they were signed.
    for (const WaitingOp& op : std::as_const(waiting_))
        if (op.state == WaitingOp::State::Sending) send(MAGIC_HUB_OP, opBody(op));

    // The open channel again (D7: events missed meanwhile are not sent again).
    if (isOpen()) {
        fetchNewest();
        fetchMembers(openHub_);
        if (!threadRoot_.isEmpty()) fetchThread(0);
        if (pins_.shown) fetchPins();
        if (threads_.shown) fetchThreads();
    }
}

void HubController::sendUnsends() {
    if (!connected_ || unsend_.isEmpty()) return;
    for (const WaitingOp& op : std::as_const(unsend_))
        send(MAGIC_HUB_UNSEND, QJsonObject{ { "hostFp", op.hostFp }, { "hub", op.hub }, { "opId", op.opId } });
    unsend_.clear();
    saveSoon();
}

void HubController::identityReady() {
    const bool fresh = storeAccount_.isEmpty();
    loadStore();
    if (!fresh || !connected_) return;
    sendUnsends();
    for (const WaitingOp& op : std::as_const(waiting_))
        if (op.state == WaitingOp::State::Sending) send(MAGIC_HUB_OP, opBody(op));
}

void HubController::onDisconnected() {
    connected_ = false;
    listPending_ = false;
    listAgain_ = false;
    historyPending_ = false;
    repliesPending_ = false;
    pins_.pending = false;
    pins_.dirty = false;
    threads_.pending = false;
    threads_.dirty = false;
    pinsInFlight_ = 0;
    threadsInFlight_ = 0;
    searchWire_ = false;
    searchWireBody_ = QJsonObject();
    searchQueued_ = QJsonObject();
    ++searchGeneration_;
    // A search on its way is lost with the connection: said, so nothing waits on it.
    if (search_.pending) {
        search_.pending = false;
        search_.loaded = true;
        search_.more = false;
        (search_.asked > 0 ? search_.moreError : search_.error) = QStringLiteral("DISCONNECTED");
        emit searchChanged();
    }
    membersPending_.clear();
    membersDirty_.clear();
    // What was fetched may have changed meanwhile: asked again when shown.
    for (MembersState& m : members_) m.stale = true;
    picturesInFlight_ = 0;
    picturesAsked_.clear();
}

void HubController::onSignedOut() {
    if (saveTimer_->isActive()) {
        saveTimer_->stop();
        save();
    }
    expiryTimer_->stop();
    onDisconnected();
    close();
    hubs_.clear();
    members_.clear();
    waiting_.clear();
    unsend_.clear();
    reads_.clear();
    readOrder_.clear();
    myReactions_.clear();
    cardOk_.clear();
    formerHosts_.clear();
    chainSeen_.clear();
    pendingMoves_.clear();
    reopen_ = {};
    verdicts_.clear();
    reloadTimer_->stop();
    reloadHub_.clear();
    storeAccount_.clear();
    emit hubsChanged();
    emit waitingChanged();
    emit unreadChanged();
}

void HubController::peersChanged() {
    // A chain verified to a host key PEERS no longer holds for that host vouches for nothing now (protocol 68).
    for (auto it = chainSeen_.begin(); it != chainSeen_.end();) {
        const Hub* h = hub(it.key());
        if (h && it.value().endsWith('|' + hostKey(*h).toHex())) {
            ++it;
            continue;
        }
        formerHosts_.remove(it.key());
        it = chainSeen_.erase(it);
    }
    cardOk_.clear();
    recheck();
    emit postsChanged();
    emit hubsChanged();
    emit threadChanged();
    emit pinsChanged();
    emit threadsChanged();
}

void HubController::refresh() {
    if (!connected_) return;
    if (listPending_) {
        listAgain_ = true;
        return;
    }
    listPending_ = true;
    send(MAGIC_HUB_LIST, QJsonObject());
}

void HubController::onList(const QJsonObject& obj) {
    listPending_ = false;
    if (listAgain_) {
        listAgain_ = false;
        refresh();
    }
    if (!ok(obj)) return;

    const QVector<Hub> before = hubs_;
    hubs_ = parseHubList(obj.value(QLatin1String("hubs")).toArray());

    // A hub listed under another host than what is held for it moved meanwhile (M7): its holders follow before anything
    // of the old pair is dropped as no longer listed.
    adoptMoves(before);

    // What belongs to hubs and channels no longer listed goes (finding 8): their members, requests, read positions.
    QSet<QString> listed, channels;
    for (const Hub& h : std::as_const(hubs_)) {
        listed.insert(h.key());
        for (const Channel& c : h.channels) channels.insert(channelKey(h.hostFp, h.hub, c.id));
    }
    for (auto it = members_.begin(); it != members_.end();)
        it = listed.contains(it.key()) ? std::next(it) : members_.erase(it);
    for (auto it = membersPending_.begin(); it != membersPending_.end();)
        it = listed.contains(it.key()) ? std::next(it) : membersPending_.erase(it);
    for (auto it = formerHosts_.begin(); it != formerHosts_.end();)
        it = listed.contains(it.key()) ? std::next(it) : formerHosts_.erase(it);
    for (auto it = chainSeen_.begin(); it != chainSeen_.end();)
        it = listed.contains(it.key()) ? std::next(it) : chainSeen_.erase(it);
    // A move waiting for its proof (review E-M2) keeps the old pair's read positions until it is followed or let go.
    QSet<QString> waitingPairs;
    for (auto it = pendingMoves_.constBegin(); it != pendingMoves_.constEnd(); ++it)
        waitingPairs.insert(hubKey(*it, it.key().mid(it.key().indexOf(QLatin1Char('/')) + 1)) + QLatin1Char('/'));
    const auto waitsForMove = [&](const QString& readKey) {
        return std::any_of(waitingPairs.begin(), waitingPairs.end(), [&](const QString& prefix) { return readKey.startsWith(prefix); });
    };
    bool readsChanged = false;
    for (auto it = reads_.begin(); it != reads_.end();) {
        if (channels.contains(it.key()) || waitsForMove(it.key())) {
            ++it;
            continue;
        }
        readOrder_.removeAll(it.key());
        it = reads_.erase(it);
        readsChanged = true;
    }

    // A channel never read here starts read: its old history is not news (D10). One whose old pair's position waits for a
    // move's proof takes that one when the move is followed.
    for (const Hub& h : std::as_const(hubs_)) {
        const auto pending = pendingMoves_.constFind(h.key());
        for (const Channel& c : h.channels) {
            const QString key = channelKey(h.hostFp, h.hub, c.id);
            if (pending != pendingMoves_.constEnd() && reads_.contains(channelKey(*pending, h.hub, c.id))) continue;
            if (!reads_.contains(key)) {
                setRead(key, c.last);
                readsChanged = true;
            }
        }
    }
    if (readsChanged) saveSoon();

    // A host back after it was away: what failed meanwhile (files, a search) may be asked again.
    QStringList back;
    for (const Hub& h : std::as_const(hubs_))
        for (const Hub& b : before)
            if (b.key() == h.key() && !b.up && h.up) back << h.key();

    // The open hub: gone, left, or its channel gone, closes; its host back fetches it again (D7).
    if (isOpen()) {
        const Hub* open = hub(openHub_);
        if (!open || !open->joined || !channel(openHub_, openChannel_)) {
            close();
        } else {
            bool wasUp = true;
            for (const Hub& h : before)
                if (h.key() == openHub_) wasUp = h.up;
            if (!wasUp && open->up) {
                fetchNewest();
                fetchMembers(openHub_);
                if (!threadRoot_.isEmpty()) fetchThread(0);
                if (pins_.shown) fetchPins();
                if (threads_.shown) fetchThreads();
            }
            markRead(openHub_, openChannel_);
        }
    }
    emit hubsChanged();
    emit unreadChanged();
    for (const QString& key : std::as_const(back)) emit hostBack(key);
}

void HubController::setRead(const QString& key, qint64 seq) {
    // Bounded: the position read longest ago goes for a new one (finding 8).
    if (!reads_.contains(key)) {
        while (reads_.size() >= kReadsMax && !readOrder_.isEmpty()) reads_.remove(readOrder_.takeFirst());
    } else {
        readOrder_.removeAll(key);
    }
    reads_.insert(key, seq);
    readOrder_.append(key);
}

const Hub* HubController::hub(const QString& key) const {
    for (const Hub& h : hubs_)
        if (h.key() == key) return &h;
    return nullptr;
}

const Channel* HubController::channel(const QString& hubKey, const QString& channelId) const {
    const Hub* h = hub(hubKey);
    if (!h) return nullptr;
    for (const Channel& c : h->channels)
        if (c.id == channelId) return &c;
    return nullptr;
}

int HubController::unread(const QString& key, const QString& channelId) const {
    const Hub* h = hub(key);
    const Channel* c = channel(key, channelId);
    if (!h || !c || !h->joined) return 0;
    if (key == openHub_ && channelId == openChannel_) return 0;
    return unreadCount(c->last, reads_.value(channelKey(h->hostFp, h->hub, c->id), c->last));
}

bool HubController::anyUnread() const {
    for (const Hub& h : hubs_)
        for (const Channel& c : h.channels)
            if (unread(h.key(), c.id) > 0) return true;
    return false;
}

QString HubController::homeName() const {
    return identity_.homeName ? identity_.homeName() : QString();
}

QString HubController::hostName(const Hub& h) const {
    if (h.hostFp.isEmpty()) return identity_.homeName ? identity_.homeName() : QString();
    if (const auto s = network::PlexusPeersStore::instance().byFingerprint(h.hostFp); s && !s->alias.isEmpty()) return s->alias;
    return h.hostAlias.isEmpty() ? h.hostFp.left(8) : h.hostAlias;
}

QByteArray HubController::hostKey(const Hub& h) const {
    if (h.hostFp.isEmpty()) return identity_.serverKey ? identity_.serverKey() : QByteArray();
    if (const auto s = network::PlexusPeersStore::instance().byFingerprint(h.hostFp); s && s->key.size() == 32) return s->key;
    return {};
}

HostKeys HubController::hostKeys(const QString& key) const {
    const Hub* h = hub(key);
    if (!h) return {};
    HostKeys keys;
    keys.current = hostKey(*h);
    keys.currentFp = h->hostFp.isEmpty() ? ownFingerprint() : h->hostFp;
    keys.former = formerHosts_.value(key);
    return keys;
}

QString HubController::moveTargetName(const Hub& h) const {
    if (!h.moving) return {};
    const QString to = ownOrFp(h.moving->to);
    if (to.isEmpty()) return identity_.homeName ? identity_.homeName() : QString();
    if (const auto s = network::PlexusPeersStore::instance().byFingerprint(to); s && s->linked && !s->alias.isEmpty()) return s->alias;

    // Only the host's word: never a name this client uses for another server (review E-L4, as serverName()).
    return vouched(h.moving->alias, to);
}

// --- The open channel ----------------------------------------------------------------------------------------

bool HubController::open(const QString& key, const QString& channelId) {
    const Hub* h = hub(key);
    if (!h || !h->joined || !channel(key, channelId)) return false;
    reopen_ = {};
    if (key == openHub_ && channelId == openChannel_) {
        markRead(key, channelId);
        return true;
    }

    const bool sameHub = key == openHub_;
    closeThread();
    dropLists(true);
    // A search is of the whole hub: kept within it, dropped for another.
    if (!sameHub) clearSearch();
    openHub_ = key;
    openChannel_ = channelId;
    posts_.clear();
    checks_.clear();
    more_ = false;
    historyFailed_ = false;
    historyPending_ = false;
    markRead(key, channelId);
    fetchNewest();
    if (!sameHub || !members_.value(key).complete) fetchMembers(key);
    // A Pinned or Threads page left open follows to the channel opened.
    if (pins_.shown) fetchPins();
    if (threads_.shown) fetchThreads();
    emit postsChanged();
    emit unreadChanged();
    return true;
}

void HubController::close() {
    if (openHub_.isEmpty()) return;
    reloadHub_.clear();
    closeThread();
    dropLists();
    clearSearch();
    openHub_.clear();
    openChannel_.clear();
    posts_.clear();
    checks_.clear();
    more_ = false;
    historyPending_ = false;
    historyFailed_ = false;
    emit postsChanged();
    emit unreadChanged();
}

void HubController::fetchNewest() {
    const Hub* h = hub(openHub_);
    if (!h || !connected_) return;

    historyPending_ = true;
    historyBefore_ = 0;
    send(MAGIC_HUB_HISTORY, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ }, { "limit", kHistoryPage } });
}

void HubController::loadOlder() {
    const Hub* h = hub(openHub_);
    if (!h || !connected_ || historyPending_ || !more_ || posts_.isEmpty()) return;
    historyPending_ = true;
    historyBefore_ = posts_.firstKey();
    send(MAGIC_HUB_HISTORY, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ },
                                         { "before", double(historyBefore_) }, { "limit", kHistoryPage } });
}

void HubController::onHistory(const QJsonObject& obj) {
    // A thread's page (protocol 65: HUB_HISTORY with thread, echoed in the answer).
    if (obj.value(QLatin1String("thread")).isString() && !obj.value(QLatin1String("thread")).toString().isEmpty()) {
        onThreadHistory(obj);
        return;
    }
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    if (key != openHub_ || obj.value(QLatin1String("channel")).toString() != openChannel_) return;
    historyPending_ = false;
    if (!ok(obj)) {
        // HOST_OFFLINE and the like: what is held stays; the page says history is on the host.
        historyFailed_ = true;
        emit postsChanged();
        return;
    }
    historyFailed_ = false;
    takeHosts(key, obj);
    takeCards(key, obj.value(QLatin1String("cards")).toArray());

    const QJsonArray list = obj.value(QLatin1String("posts")).toArray();
    const qsizetype held = posts_.size();
    qint64 pageOldest = 0;
    int taken = 0;
    for (const QJsonValue& v : list) {
        if (++taken > kHistoryPage) break;
        if (auto p = parsePost(v.toObject())) {
            if (pageOldest == 0 || p->seq < pageOldest) pageOldest = p->seq;
            takePost(std::move(*p), false);
        }
    }
    // A page older than the oldest held says whether there is more; the newest page only when nothing older is held.
    if (historyBefore_ != 0 || posts_.size() <= list.size()) more_ = obj.value(QLatin1String("more")).toBool();

    // An older page of nothing but removed posts and replies shows nothing: the next one is asked for from the page's own
    // oldest, or Load older would ask for the same page forever (17g-7, after a ban took many posts). A few pages at most.
    if (historyBefore_ != 0 && more_ && posts_.size() == held && pageOldest > 0 && pageOldest < historyBefore_
        && ++emptyPages_ <= 20) {
        const Hub* h = hub(openHub_);
        if (h && connected_) {
            historyPending_ = true;
            historyBefore_ = pageOldest;
            send(MAGIC_HUB_HISTORY, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ },
                                                 { "before", double(historyBefore_) }, { "limit", kHistoryPage } });
            return;
        }
    }
    emptyPages_ = 0;

    // Never more than kPostsKept: the oldest go, and may be asked for again.
    while (posts_.size() > kPostsKept) {
        checks_.remove(posts_.firstKey());
        posts_.remove(posts_.firstKey());
        more_ = true;
    }
    markRead(openHub_, openChannel_);
    emit postsChanged();
}

void HubController::takeCards(const QString& key, const QJsonArray& cards) {
    int taken = 0;
    for (const QJsonValue& v : cards) {
        if (++taken > kHistoryPage * 4) break;
        if (auto c = parseCard(v.toObject())) addCard(key, *c);
    }
}

bool HubController::addCard(const QString& key, Card c) {
    c.fp = ownOrFp(c.fp);
    MembersState& state = members_[key];
    bool changed = false;
    if (!c.fp.isEmpty() && state.leftKeys.size() < kServersMax * 4 && keyMatches(c.serverKey, c.fp) && !state.leftKeys.contains(c.fp)) {
        state.leftKeys.insert(c.fp, c.serverKey);
        changed = true;
    }
    QVector<Card>& held = state.cards[c.key()];

    // One per signing key: the newest kept (finding 3); a member has a few at most.
    for (Card& h : held)
        if (h.signPub == c.signPub) {
            if (c.issuedAt <= h.issuedAt) return changed;
            h = c;
            return true;
        }
    if (held.size() >= 8) {
        auto oldest = std::min_element(held.begin(), held.end(), [](const Card& a, const Card& b) { return a.issuedAt < b.issuedAt; });
        if (oldest->issuedAt >= c.issuedAt) return changed;
        *oldest = c;
        return true;
    }
    if (held.isEmpty() && state.cards.size() > kMembersMax * 2) {
        state.cards.remove(c.key());
        return changed;
    }
    held.append(c);
    return true;
}

ServerKey HubController::authorKey(const QString& key, const QString& fp) const {
    const auto linked = [](const QString& serverFp) {
        const auto s = network::PlexusPeersStore::instance().byFingerprint(serverFp);
        return s && s->linked ? s->key : QByteArray();
    };
    const MembersState& state = members(key);
    const ServerKey found = keyForServer(fp, ownFingerprint(), identity_.serverKey ? identity_.serverKey() : QByteArray(), linked,
                                         state.servers);
    if (found.source != KeySource::Unknown) return found;

    // A server that left the hub is in no list any more: the key its members' cards carry stands in (held to the
    // fingerprint when it was taken).
    const auto kept = state.leftKeys.constFind(fp);
    return kept != state.leftKeys.constEnd() ? ServerKey{ *kept, KeySource::ViaHost } : ServerKey{};
}

bool HubController::cardOk(const QString& key, const Card& c) const {
    const QString cacheKey = key + QLatin1Char('|') + c.key() + QLatin1Char('|') + QString::fromLatin1(c.signPub.toHex())
                           + QLatin1Char('|') + QString::number(c.issuedAt) + QLatin1Char('|') + c.host;
    if (const auto it = cardOk_.constFind(cacheKey); it != cardOk_.constEnd()) return *it;
    const Hub* h = hub(key);
    // Under the host key it was issued for (protocol 68: a former host's, vouched for by the chain).
    bool okay = h && cardVerifies(authorKey(key, c.fp), hostKeys(key).of(c.host), h->hub, c);

    // This server's own people in a hub hosted elsewhere: the card says what this client knows of them, or it is
    // refused (finding 2: the host could swap in a card from an old join).
    if (okay && h && !h->hostFp.isEmpty() && c.fp.isEmpty() && identity_.localMember)
        if (const auto known = identity_.localMember(c.userId))
            okay = known->first == c.username && (known->second.isEmpty() || known->second == c.displayName);
    if (cardOk_.size() > 20000) cardOk_.clear();
    cardOk_.insert(cacheKey, okay);
    return okay;
}

void HubController::markMine(Post& post) const {
    const Hub* h = hub(openHub_);
    if (!h || h->hostFp.isEmpty()) return;   // the host's own members are told exactly
    for (Reaction& r : post.reactions)
        r.mine = myReactions_.contains(openHub_ + QLatin1Char('|') + post.postId + QLatin1Char('|') + r.emoji);
}

bool HubController::settle(const QString& key, const QString& postId) {
    // A waiting post whose postId the host shows (history or event, any channel of the hub) was stored (finding 4a).
    for (int i = 0; i < waiting_.size(); ++i)
        if (waiting_[i].shown() && waiting_[i].postId == postId && waiting_[i].hubKey() == key) {
            waiting_.removeAt(i);
            saveSoon();
            emit waitingChanged();
            return true;
        }
    return false;
}

bool HubController::takePost(Post post, bool fromEvent) {
    post.authorFp = ownOrFp(post.authorFp);
    settle(openHub_, post.postId);

    // A reply never shows in the channel (E6); a post taken down goes as a deleted one does (E4).
    if (post.isReply()) return false;
    if (post.removed) {
        const bool had = posts_.contains(post.seq);
        posts_.remove(post.seq);
        checks_.remove(post.seq);
        if (post.postId == threadRoot_) closeThread();
        return had;
    }

    // History says "mine" exactly for the member who asked; an event to a remote member does not (the actor rule).
    if (fromEvent) {
        markMine(post);
    } else {
        for (const Reaction& r : post.reactions) {
            const QString mark = openHub_ + QLatin1Char('|') + post.postId + QLatin1Char('|') + r.emoji;
            if (r.mine && myReactions_.size() < 10000) myReactions_.insert(mark);
            else if (!r.mine) myReactions_.remove(mark);
        }
    }

    // Only what verifies is applied (finding 10): a forged edit or delete leaves the verified post as it was.
    const Verdict verdict = verifyPost(post);
    std::optional<std::pair<Post, Check>> held;
    if (const auto it = posts_.constFind(post.seq); it != posts_.constEnd()) held = std::make_pair(*it, checks_.value(post.seq));
    auto merged = merge(held, post, verdict);
    if (!merged) {
        const bool had = held.has_value();
        posts_.remove(post.seq);
        checks_.remove(post.seq);
        // The open thread's root deleted (a history page after a reconnect too): the thread closes.
        if (post.postId == threadRoot_ && post.deleted) closeThread();
        return had;
    }
    // The host's reaction counts, pin and replies go with any version (D6: host-trusted, not signed).
    merged->first.reactions = post.reactions;
    merged->first.pinned = post.pinned;
    merged->first.replies = post.replies;
    merged->first.repliesLast = post.repliesLast;
    posts_.insert(post.seq, merged->first);
    checks_.insert(post.seq, merged->second);

    // The open thread's root as the list holds it now: an edit or a new count reaches the thread's top too.
    if (post.postId == threadRoot_ && threadRootPost_) {
        threadRootPost_ = merged->first;
        threadRootCheck_ = merged->second;
        emit threadChanged();
    }
    return true;
}

void HubController::onEvent(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    const QString kind = obj.value(QLatin1String("kind")).toString();
    if (!hub(key)) return;
    takeHosts(key, obj);

    // A rank changed (protocol 65): the host's word, for menus, the composer and the members' lines.
    if (kind == QLatin1String("role")) {
        const QJsonObject target = obj.value(QLatin1String("target")).toObject();
        const QString fp = target.value(QLatin1String("fp")).toString();
        const QString id = userIdOf(target.value(QLatin1String("userId")));
        const auto rank = hubwire::rankOf(obj.value(QLatin1String("role")).toString());
        if (!isHostFp(fp) || id.isEmpty() || !rank || *rank == Rank::Owner) return;
        MembersState& m = members_[key];
        const QString mk = memberKey(ownOrFp(fp), id);
        if (*rank == Rank::Member) m.roles.remove(mk);
        else if (m.roles.contains(mk) || m.roles.size() <= kRoleHoldersMax) m.roles.insert(mk, *rank);
        m.admins.removeAll(mk);
        if (*rank == Rank::Admin) m.admins.append(mk);
        emit membersChanged(key);
        if (isSelf(fp, id)) emit hubsChanged();
        return;
    }

    // Someone else was taken out (E4): gone from the members list; this account's own is HUB_OUT.
    if (kind == QLatin1String("out") || kind == QLatin1String("left")) {
        // Taken out, or gone on their own or with their account: out of the list, its counts down; their cards stay so
        // their posts still verify.
        const QJsonObject target = obj.value(QLatin1String("target")).toObject();
        const QString fp = target.value(QLatin1String("fp")).toString();
        const QString id = userIdOf(target.value(QLatin1String("userId")));
        if (!isHostFp(fp) || id.isEmpty() || !members_.contains(key)) return;
        MembersState& m = members_[key];
        const QString mk = memberKey(ownOrFp(fp), id);
        if (m.order.removeAll(mk) > 0) {
            m.total = std::max(0, m.total - 1);
            for (ServerEntry& s : m.servers)
                if (s.fp == ownOrFp(fp)) s.members = std::max(0, s.members - 1);
        }
        m.roles.remove(mk);
        m.admins.removeAll(mk);
        emit membersChanged(key);
        return;
    }

    // A member joined (or joined again): in the list at once, shown only once their card verifies (D5).
    if (kind == QLatin1String("joined")) {
        const auto c = parseCard(obj.value(QLatin1String("card")).toObject());
        // No server named, none taken (an empty object would read as this server's, with no key).
        auto srv = obj.value(QLatin1String("server")).isObject() ? parseServer(obj.value(QLatin1String("server")).toObject())
                                                                  : std::optional<ServerEntry>();
        if (!c || !members_.contains(key)) return;
        MembersState& m = members_[key];
        Card card = *c;
        card.fp = ownOrFp(card.fp);
        // Their server as the host reports it, when the list lacks it (a server that just took part): the key D5 may use.
        bool serverAdded = false;
        if (srv && ownOrFp(srv->fp) == card.fp && m.servers.size() < kServersMax) {
            srv->fp = card.fp;
            const bool known = std::any_of(m.servers.begin(), m.servers.end(), [&](const ServerEntry& s) { return s.fp == card.fp; });
            if (!known) {
                srv->members = 0;
                m.servers.append(*srv);
                cardOk_.clear();
                serverAdded = true;
            }
        }
        const QString mk = card.key();
        const bool cardAdded = addCard(key, card);

        // The same word again (a repeated event, a host replaying it): nothing changed, nothing is checked or drawn
        // again (review E-M1).
        if (!serverAdded && !cardAdded && m.order.contains(mk)) return;
        if (!cardOk(key, card)) {
            emit membersChanged(key);
            return;
        }
        if (!m.order.contains(mk) && m.order.size() < kMembersMax) {
            m.order.append(mk);
            m.total += 1;
            for (ServerEntry& s : m.servers)
                if (s.fp == card.fp) s.members += 1;
        }

        // Their posts only, unless a server's key came with them (then anyone of that server's may verify now).
        if (key == openHub_ && recheck(serverAdded ? QString() : mk)) emit postsChanged();
        emit membersChanged(key);
        return;
    }

    // Many changed at once (a server left or was removed): the list again, once, when it shows; else when it opens.
    if (kind == QLatin1String("members")) {
        if (!members_.contains(key)) return;
        members_[key].stale = true;
        if (key == openHub_ && membersShown_) fetchMembers(key);
        return;
    }

    // The hub's channels changed: the list says how.
    if (kind == QLatin1String("channels")) {
        refresh();
        return;
    }

    // Content removed in bulk (protocol 69: a ban's posts past the first events, an account's posts on deletion): what
    // is held of the open hub goes and is asked for again, once for a burst. Nothing is held of a hub not open.
    if (kind == QLatin1String("reload")) {
        if (key != openHub_) return;
        reloadHub_ = key;
        if (!reloadTimer_->isActive()) {
            reloadWaits_ = 0;
            reloadTimer_->start();
        }
        return;
    }

    const QString channelId = obj.value(QLatin1String("channel")).toString();
    auto post = parsePost(obj.value(QLatin1String("post")).toObject());
    if (!post || !model::ids::isHexId(channelId)) return;
    // The act's card and the post's (one per signing key that signed it).
    takeCards(key, obj.value(QLatin1String("cards")).toArray());
    if (obj.contains(QLatin1String("card"))) takeCards(key, QJsonArray{ obj.value(QLatin1String("card")) });
    settle(key, post->postId);

    // A reaction: whether it was this account's (the host tells remote members no "mine").
    if (obj.value(QLatin1String("kind")).toString() == QLatin1String("react")) {
        const QJsonObject actor = obj.value(QLatin1String("actor")).toObject();
        const QString emoji = obj.value(QLatin1String("emoji")).toString();
        const bool self = ownOrFp(actor.value(QLatin1String("fp")).toString()).isEmpty() && identity_.userId
                       && userIdOf(actor.value(QLatin1String("userId"))) == identity_.userId();
        if (self && isEmoji(emoji)) {
            const QString mark = key + QLatin1Char('|') + post->postId + QLatin1Char('|') + emoji;
            if (obj.value(QLatin1String("on")).toBool()) {
                if (myReactions_.size() < 10000) myReactions_.insert(mark);
            } else {
                myReactions_.remove(mark);
            }
        }
    }

    // A reply lives in its root's thread: never the channel's history, never its newest seq (E6).
    if (post->isReply()) {
        onReplyEvent(key, channelId, std::move(*post), obj.value(QLatin1String("root")).toObject());
        return;
    }

    // Pins: the open list follows from its first page (E7).
    const bool openChannel = key == openHub_ && channelId == openChannel_;
    if (openChannel && (kind == QLatin1String("pin") || kind == QLatin1String("unpin") || post->removed || post->deleted)) {
        // While the page shows, once (coalesced); hidden, what it held is stale and is asked for when it opens again.
        if (pins_.shown) fetchPins();
        else pins_ = ListState();
    }
    // A root taken down or deleted leaves the threads list, and the open thread closes.
    if (openChannel && (post->removed || post->deleted)) {
        const auto drop = [&](ListState& list) {
            const auto before = list.posts.size();
            list.posts.erase(std::remove_if(list.posts.begin(), list.posts.end(), [&](const Post& p) { return p.postId == post->postId; }),
                             list.posts.end());
            return list.posts.size() != before;
        };
        if (drop(threads_)) emit threadsChanged();
        if (drop(pins_)) emit pinsChanged();
        if (threadRoot_ == post->postId) closeThread();
    }

    // The channel's newest seq moves on, open or not: what is not open becomes unread (D10); said only when a count changed.
    const int unreadBefore = unread(key, channelId);
    for (Hub& h : hubs_)
        if (h.key() == key && kind == QLatin1String("post"))
            for (Channel& c : h.channels)
                if (c.id == channelId && post->seq > c.last) c.last = post->seq;

    if (key == openHub_ && channelId == openChannel_) {
        const qint64 seq = post->seq;
        const bool added = !posts_.contains(seq);
        const bool changed = takePost(std::move(*post), true);
        while (posts_.size() > kPostsKept) {
            checks_.remove(posts_.firstKey());
            posts_.remove(posts_.firstKey());
            more_ = true;
        }
        markRead(key, channelId);
        if (changed) emit postChanged(seq, added && posts_.contains(seq));
    }
    if (unread(key, channelId) != unreadBefore) emit unreadChanged();
}

void HubController::markRead(const QString& key, const QString& channelId) {
    const Hub* h = hub(key);
    const Channel* c = channel(key, channelId);
    if (!h || !c) return;
    qint64 last = c->last;
    if (key == openHub_ && channelId == openChannel_ && !posts_.isEmpty()) last = std::max(last, posts_.lastKey());
    const QString rk = channelKey(h->hostFp, h->hub, c->id);
    if (reads_.value(rk, -1) >= last) return;
    setRead(rk, last);
    saveSoon();
}

// --- Members -------------------------------------------------------------------------------------------------

void HubController::fetchMembers(const QString& key) {
    const Hub* h = hub(key);
    if (!h || !connected_) return;
    // One fetch at a time: asked again meanwhile, once more after it (a burst of members {} events costs one).
    if (membersPending_.contains(key)) {
        membersDirty_.insert(key);
        return;
    }
    MembersState& m = members_[key];
    // The list stays as it is until the first page replaces it.
    m.complete = false;
    m.stale = false;
    m.failed = false;
    m.ranksOnly = false;
    membersPending_.insert(key, 0);
    send(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "offset", 0 }, { "limit", kMembersPage } });
}

void HubController::onMembers(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    const auto pending = membersPending_.constFind(key);
    if (pending == membersPending_.constEnd()) return;
    const int offset = *pending;
    // The page asked for only (the answer echoes its offset; another's page, as Settings' Hub roles asks, is not ours).
    if (obj.contains(QLatin1String("offset")) && obj.value(QLatin1String("offset")).toInt(-1) != offset) return;
    membersPending_.remove(key);
    const Hub* h = hub(key);
    if (!h) return;
    if (!ok(obj)) {
        members_[key].failed = true;
        membersDirty_.remove(key);
        emit membersChanged(key);
        return;
    }

    takeHosts(key, obj);
    Members page = parseMembers(obj);
    {
        MembersState& state = members_[key];
        state.total = page.total;
        // The ranks come on every page (protocol 65): the newest word counts.
        if (offset == 0 || !page.roles.isEmpty()) {
            state.roles.clear();
            for (auto it = page.roles.constBegin(); it != page.roles.constEnd(); ++it) {
                const int slash = it.key().indexOf(QLatin1Char('/'));
                state.roles.insert(ownOrFp(it.key().left(slash)) + it.key().mid(slash), it.value());
            }
        }
        if (offset == 0) {
            state.order.clear();
            for (QString& admin : page.admins) {
                const int slash = admin.indexOf(QLatin1Char('/'));
                admin = ownOrFp(admin.left(slash)) + admin.mid(slash);
            }
            state.admins = page.admins;
            for (ServerEntry& s : page.servers) s.fp = ownOrFp(s.fp);
            state.servers = page.servers;
            cardOk_.clear();   // the host's word on servers may have changed
        }
    }
    for (const Card& c : std::as_const(page.members)) {
        addCard(key, c);
        MembersState& state = members_[key];
        const QString mk = memberKey(ownOrFp(c.fp), c.userId);
        if (!state.order.contains(mk) && state.order.size() < kMembersMax) state.order.append(mk);
    }

    // The next page from where this one ended (a page may come short: link frames are capped), until the total.
    MembersState& state = members_[key];
    const int got = int(obj.value(QLatin1String("members")).toArray().size());
    const int next = offset + got;
    if (got > 0 && next < std::min(state.total, kMembersMax) && state.order.size() < kMembersMax && !state.ranksOnly) {
        membersPending_.insert(key, next);
        send(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "offset", next }, { "limit", kMembersPage } });
    } else {
        state.complete = !state.ranksOnly;   // a ranks-only page leaves the members to fetch when the hub opens
        if (membersDirty_.remove(key)) fetchMembers(key);

        // A move the list named waits no longer once every page is in without a chain naming the old host: not a move.
        // The old pair's read positions go; its waiting acts stay as they are until they fail or expire.
        if (state.complete && pendingMoves_.contains(key)) {
            if (reopen_.first == key) reopen_ = {};
            const QString prefix = hubKey(pendingMoves_.take(key), h->hub) + QLatin1Char('/');
            for (auto it = reads_.begin(); it != reads_.end();) {
                if (!it.key().startsWith(prefix)) {
                    ++it;
                    continue;
                }
                readOrder_.removeAll(it.key());
                it = reads_.erase(it);
            }
            saveSoon();
        }
    }

    // Checked again with what the page brought; drawn again only when a check changed (the members' own lines follow
    // membersChanged, which the window draws once for a burst of pages).
    if (key == openHub_ && recheck()) emit postsChanged();
    emit membersChanged(key);
}

const HubController::MembersState& HubController::members(const QString& key) const {
    const auto it = members_.constFind(key);
    return it == members_.constEnd() ? noMembers() : *it;
}

const Card* HubController::card(const QString& key, const QString& fp, const QString& userId) const {
    const auto it = members_.constFind(key);
    if (it == members_.constEnd()) return nullptr;
    const auto held = it->cards.constFind(memberKey(ownOrFp(fp), userId));
    if (held == it->cards.constEnd()) return nullptr;

    // The newest card that verifies: only signed fields are ever shown (finding 2).
    const Card* best = nullptr;
    for (const Card& c : *held)
        if ((!best || c.issuedAt > best->issuedAt) && cardOk(key, c)) best = &c;
    return best;
}

bool HubController::isAdmin(const QString& key, const QString& fp, const QString& userId) const {
    return rankOf(key, fp, userId) >= Rank::Admin;
}

Rank HubController::rankOf(const QString& key, const QString& fp, const QString& userId) const {
    const MembersState& m = members(key);
    const QString mk = memberKey(ownOrFp(fp), userId);
    const Rank held = m.roles.value(mk, Rank::Member);
    // admins (owner and admins) as 17g-5 said it: at least admin.
    return held < Rank::Admin && m.admins.contains(mk) ? Rank::Admin : held;
}

Rank HubController::myRank(const QString& key) const {
    return identity_.userId ? rankOf(key, QString(), identity_.userId()) : Rank::Member;
}

bool HubController::isSelf(const QString& fp, const QString& userId) const {
    return ownOrFp(fp).isEmpty() && identity_.userId && !userId.isEmpty() && userId == identity_.userId();
}

bool HubController::mayPost(const QString& key, const QString& channelId) const {
    const Hub* h = hub(key);
    const Channel* c = channel(key, channelId);
    if (!h || !c || !h->joined) return false;
    if (!c->announcement) return true;
    return mayAdminister(myRank(key));
}

bool HubController::mayEditChannels(const QString& key) const {
    const Hub* h = hub(key);
    return h && h->joined && mayAdminister(myRank(key));
}

const ServerEntry* HubController::server(const QString& key, const QString& fp) const {
    const auto it = members_.constFind(key);
    if (it == members_.constEnd()) return nullptr;
    const QString wanted = ownOrFp(fp);
    for (const ServerEntry& s : it->servers)
        if (s.fp == wanted) return &s;
    return nullptr;
}

QString HubController::serverName(const QString& key, const QString& fp) const {
    const QString wanted = ownOrFp(fp);
    if (wanted.isEmpty()) return identity_.homeName ? identity_.homeName() : QString();
    if (const auto s = network::PlexusPeersStore::instance().byFingerprint(wanted); s && s->linked && !s->alias.isEmpty()) return s->alias;
    if (const Hub* h = hub(key); h && h->hostFp == wanted) return hostName(*h);

    // Only the host's word: never a name this client uses for another server (finding 5).
    const ServerEntry* s = server(key, wanted);
    return vouched(s ? s->alias : QString(), wanted);
}

QString HubController::vouched(const QString& alias, const QString& fp) const {
    QStringList taken{ identity_.homeName ? identity_.homeName() : QString() };
    for (const auto& linked : network::PlexusPeersStore::instance().linked()) taken << linked.alias;
    return vouchedName(alias, fp, taken);
}

QByteArray HubController::serverKeyOf(const QString& key, const QString& fp) const {
    // The key D5 would check a card with: own, linked, or vouched for by the host and matching the fingerprint.
    return authorKey(key, ownOrFp(fp)).key;
}

QString HubController::serverIconOf(const QString& key, const QString& fp) const {
    // Icons only of servers this one links with: a server known only by the host's word gets its letter (finding 5).
    // This server shows its own icon, as its header does (17h-fix).
    Q_UNUSED(key);
    const QString wanted = ownOrFp(fp);
    if (wanted.isEmpty()) return identity_.homeIcon ? identity_.homeIcon() : QString();
    if (const auto s = network::PlexusPeersStore::instance().byFingerprint(wanted); s && s->linked) return s->iconHash;
    return {};
}

void HubController::wantPicture(const QString& key, const Card& c) {
    if (c.avatarHash.isEmpty() || !connected_) return;
    const QString asked = key + QLatin1Char('|') + c.avatarHash;
    if (picturesAsked_.contains(asked) || picturesInFlight_ >= kPicturesInFlight || picturesAsked_.size() >= kPicturesPerHub * 4) return;
    if (!synapsys::utils::AvatarStore::instance().get(c.avatarHash).isEmpty()) return;
    const Hub* h = hub(key);
    if (!h) return;
    picturesAsked_.insert(asked);
    ++picturesInFlight_;
    send(MAGIC_HUB_AVATAR, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "fp", c.fp }, { "userId", c.userId },
                                        { "hash", c.avatarHash } });
}

void HubController::onAvatar(const QJsonObject& obj) {
    picturesInFlight_ = std::max(0, picturesInFlight_ - 1);
    if (!ok(obj)) return;

    // Kept only when it is the picture asked for: its hash says so (the store checks again).
    const QString hash = obj.value(QLatin1String("hash")).toString();
    const QString data = obj.value(QLatin1String("data")).toString();
    if (hash.size() != 64 || data.isEmpty() || data.size() > 4 * 1024 * 1024 || model::User::avatarHashOf(data) != hash) return;
    // Only a picture asked for, by the hash a verified card names.
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    if (!picturesAsked_.contains(key + QLatin1Char('|') + hash)) return;
    if (synapsys::utils::AvatarStore::instance().put(hash, data)) emit pictureStored(hash);
}

// --- Checks --------------------------------------------------------------------------------------------------

Verdict HubController::verifyPost(const Post& post) const {
    return verifyPostIn(openHub_, openChannel_, post);
}

Verdict HubController::verifyPostIn(const QString& key, const QString& channelId, const Post& post) const {
    const Hub* h = hub(key);
    if (!h) return {};

    // The signing keys of the author's cards that verify (each card checked once: cardOk_ keeps the answer).
    QVector<QByteArray> keys;
    const auto it = members_.constFind(key);
    if (it != members_.constEnd())
        for (const Card& c : it->cards.value(memberKey(post.authorFp, post.authorId)))
            if (cardOk(key, c)) keys.append(c.signPub);
    if (keys.isEmpty()) {
        // None that verifies: none held at all, or the held ones fail.
        Verdict v;
        const bool anyHeld = it != members_.constEnd() && !it->cards.value(memberKey(post.authorFp, post.authorId)).isEmpty();
        v.check = !anyHeld ? Check::NoCard : authorKey(key, post.authorFp).source == KeySource::Unknown ? Check::NoKey : Check::BadCard;
        return v;
    }
    std::sort(keys.begin(), keys.end());

    // The same post against the same keys has the same verdict (review E-M1): it is worked out once. The key holds
    // everything the verdict depends on, so a card, server key or chain that changes asks again by itself.
    const HostKeys hosts = hostKeys(key);
    const ServerKey author = authorKey(key, post.authorFp);
    const QByteArray cacheKey = verdictKey(post, hosts, h->hub, channelId, keys, author);
    if (const auto known = verdicts_.constFind(cacheKey); known != verdicts_.constEnd()) return *known;
    const Verdict v = verifyPostKeys(post, hosts, h->hub, channelId, keys, author);
    if (verdicts_.size() >= kVerdictsKept) verdicts_.clear();
    verdicts_.insert(cacheKey, v);
    return v;
}

void HubController::stripForgedEdit(Post& post, const Verdict& verdict) {
    // A post that verifies but whose edit does not: the post's own words and files stay (finding 10). One that does not
    // verify is not shown at all, and keeps its edit for a later check.
    if (verdict.check != Check::Valid || !post.edited || verdict.editValid) return;
    post.edited = false;
    post.editText.clear();
    post.editSig.clear();
    post.editTime = 0;
    post.editFiles.clear();
    post.editHost.clear();
}

bool HubController::recheck(const QString& author) {
    // Held posts are the verified versions, or the failed ones as they came: checked again with the cards held now.
    // Every list: a check that turned Valid strips a forged edit there too (review 2). Only one author's when asked.
    bool changed = false;
    const auto one = [&](const QString& channelId, Post& p, Check& check) {
        if (!author.isEmpty() && memberKey(p.authorFp, p.authorId) != author) return;
        const Verdict v = verifyPostIn(openHub_, channelId, p);
        const bool hadEdit = p.edited;
        stripForgedEdit(p, v);
        changed = changed || check != v.check || hadEdit != p.edited;
        check = v.check;
    };
    const auto again = [&](QMap<qint64, Post>& posts, QHash<qint64, Check>& checks) {
        for (auto it = posts.begin(); it != posts.end(); ++it) {
            Check check = checks.value(it.key(), Check::NoCard);
            one(openChannel_, *it, check);
            checks.insert(it.key(), check);
        }
    };
    again(posts_, checks_);
    again(replies_, replyChecks_);
    if (threadRootPost_) one(openChannel_, *threadRootPost_, threadRootCheck_);
    for (ListState* list : { &pins_, &threads_ })
        for (Post& p : list->posts) {
            Check check = list->checks.value(p.postId, Check::NoCard);
            one(openChannel_, p, check);
            list->checks.insert(p.postId, check);
        }
    for (Found& f : search_.found) {
        Check check = search_.checks.value(f.post.postId, Check::NoCard);
        one(f.channel, f.post, check);
        search_.checks.insert(f.post.postId, check);
    }
    return changed;
}

// --- Acts ----------------------------------------------------------------------------------------------------

bool HubController::sign(WaitingOp& op) const {
    const Hub* h = hub(op.hubKey());
    if (!h || !identity_.signPrivateKey || !identity_.serverKey || !identity_.userId) return false;
    // Never for no host key (a Retry after a move to a host whose key is not known yet): that act could verify nowhere.
    if (hostKey(*h).size() != 32) return false;
    const Act a{ hostKey(*h), op.hub, op.channel, identity_.serverKey(), identity_.userId(), op.op, op.postId, op.timeMs,
                 payloadFor(op) };
    op.sig = signAct(identity_.signPrivateKey(), a);
    return op.sig.size() == 64;
}

HubController::ActError HubController::act(const QString& op, const QString& postId, const QString& text, const QString& emoji,
                                           const QVector<FileRef>& files) {
    WaitingOp w;
    w.channel = openChannel_;
    w.op = op;
    w.postId = postId;
    w.text = text;
    w.emoji = emoji;
    w.files = files;
    return actIn(openHub_, w);
}

namespace {
    /** @return Whether @p files may go on a post: at most kFilesMax, each well formed and once. */
    bool filesFit(const QVector<FileRef>& files) {
        if (files.size() > kFilesMax) return false;
        QSet<QString> seen;
        for (const FileRef& f : files) {
            if (!model::ids::isHexId(f.id) || !isBlobHash(f.hash) || seen.contains(f.id)) return false;
            seen.insert(f.id);
        }
        return true;
    }
}

HubController::ActError HubController::actIn(const QString& key, WaitingOp w) {
    const Hub* h = hub(key);
    if (!h || !h->joined) return ActError::NotFound;
    if (!isHubAct(w.op) && !channel(key, w.channel)) return ActError::NotFound;
    // Read-only while it moves (M3): the host would answer MOVING; only the owner's cancel goes.
    if (h->moving && w.op != QLatin1String("movecancel")) return ActError::Moving;

    // What the list shows and the other acts are capped apart, so hidden acts never keep a post from going (finding 4d).
    const bool shown = w.shown();
    const int same = int(std::count_if(waiting_.begin(), waiting_.end(), [&](const WaitingOp& x) { return x.shown() == shown; }));
    if (same >= kWaitingMax) return ActError::Full;

    w.hostFp = h->hostFp;
    w.hub = h->hub;
    w.opId = newId();
    // A member act names the hub as its channel and itself as its post (protocol 65), so each is used once.
    if (isHubAct(w.op)) {
        w.channel = h->hub;
        w.postId = w.opId;
    }
    w.timeMs = now();
    w.queuedMs = w.timeMs;
    if (hostKey(*h).isEmpty() || !sign(w)) return ActError::NoKey;

    if ((w.op == QLatin1String("react") || w.op == QLatin1String("unreact")) && myReactions_.size() < 10000) {
        const QString mark = key + QLatin1Char('|') + w.postId + QLatin1Char('|') + w.emoji;
        if (w.op == QLatin1String("react")) myReactions_.insert(mark);
        else myReactions_.remove(mark);
    }
    waiting_.append(w);
    saveSoon();
    if (connected_) send(MAGIC_HUB_OP, opBody(w));
    if (!expiryTimer_->isActive()) expiryTimer_->start();
    emit waitingChanged();
    return ActError::None;
}

HubController::ActError HubController::post(const QString& typed, const QVector<FileRef>& files) {
    const QString text = typed.trimmed();
    if (text.isEmpty()) return ActError::Empty;
    if (!textFits(text)) return ActError::TooLong;
    if (!filesFit(files)) return ActError::Full;
    if (!mayPost(openHub_, openChannel_)) return ActError::NotAllowed;
    return act(QStringLiteral("post"), newId(), text, QString(), files);
}

HubController::ActError HubController::edit(const QString& postId, const QString& typed, const QVector<FileRef>& files) {
    const QString text = typed.trimmed();
    if (text.isEmpty()) return ActError::Empty;
    if (!textFits(text)) return ActError::TooLong;
    // The list's or the thread's copy, the one events keep current (a pin's or a result's may be older; review 12).
    auto p = heldPost(postId);
    if (!p) p = findPost(postId);
    if (!p || p->deleted || !isSelf(p->authorFp, p->authorId)) return ActError::NotAllowed;
    // An edit keeps or drops the post's files, never adds one (F3).
    for (const FileRef& f : files)
        if (!p->shownFiles().contains(f)) return ActError::NotAllowed;
    if (!filesFit(files)) return ActError::NotAllowed;
    return act(QStringLiteral("edit"), postId, text, QString(), files);
}

HubController::ActError HubController::remove(const QString& postId) {
    const auto p = findPost(postId);
    if (!p || p->deleted || !isSelf(p->authorFp, p->authorId)) return ActError::NotAllowed;
    return act(QStringLiteral("delete"), postId, QString(), QString());
}

HubController::ActError HubController::react(const QString& postId, const QString& emoji, bool on) {
    if (!isEmoji(emoji)) return ActError::NotAllowed;
    const auto p = findPost(postId);
    if (!p || p->deleted) return ActError::NotFound;
    const int kinds = int(p->reactions.size());
    bool had = false;
    for (const Reaction& r : p->reactions) had = had || r.emoji == emoji;
    if (on && !had && kinds >= kDistinctEmojiMax) return ActError::Full;
    return act(on ? QStringLiteral("react") : QStringLiteral("unreact"), postId, QString(), emoji);
}

/** @brief A waiting act the host refused or that expired: what it means here. */
void HubController::refuseOrExpire(int index, WaitingOp::State state, const QString& error) {
    WaitingOp& w = waiting_[index];

    // A post sent again after a Retry, refused as its postId is taken: the first one was stored (finding 4b).
    if (w.shown() && w.retried && error == QLatin1String("NOT_ALLOWED")) {
        const QString key = w.hubKey();
        const bool reply = w.op == QLatin1String("reply");
        waiting_.removeAt(index);
        if (key == openHub_) {
            if (reply && !threadRoot_.isEmpty()) fetchThread(0);
            else if (!reply) fetchNewest();
        }
        return;
    }

    // Edits, deletes and reactions are not shown while they wait: they go, and say why (finding 4c); a reaction's
    // mark here is taken back (finding 12).
    if (!w.shown()) {
        const QString mark = w.hubKey() + QLatin1Char('|') + w.postId + QLatin1Char('|') + w.emoji;
        if (w.op == QLatin1String("react")) myReactions_.remove(mark);
        else if (w.op == QLatin1String("unreact") && myReactions_.size() < 10000) myReactions_.insert(mark);
        const QString op = w.op;
        waiting_.removeAt(index);
        emit actFailed(op, state == WaitingOp::State::Expired ? QStringLiteral("EXPIRED") : error);
        if (isOpen()) emit postsChanged();
        return;
    }
    w.state = state;
    w.error = error;
}

void HubController::onOpAnswer(const QJsonObject& obj) {
    const QString opId = obj.value(QLatin1String("opId")).toString();
    for (int i = 0; i < waiting_.size(); ++i) {
        if (waiting_[i].opId != opId) continue;
        const QString status = obj.value(QLatin1String("status")).toString();
        const QString hostFp = waiting_[i].hostFp, hubId = waiting_[i].hub;
        // The owner's move started (a hub hosted here answers at once): which servers cannot follow.
        if (status == QLatin1String("stored") && waiting_[i].op == QLatin1String("move"))
            moveStartedFrom(waiting_[i], obj);
        if (status == QLatin1String("stored")) waiting_.removeAt(i);   // its event brings the post
        else if (status == QLatin1String("queued")) waiting_[i].state = WaitingOp::State::Queued;
        else refuseOrExpire(i, WaitingOp::State::Refused, moveErrorWord(obj));
        saveSoon();
        emit waitingChanged();
        followMoved(hostFp, hubId, obj);
        return;
    }
}

void HubController::onOpState(const QJsonObject& obj) {
    const QString opId = obj.value(QLatin1String("opId")).toString();
    const QString state = obj.value(QLatin1String("state")).toString();
    for (int i = 0; i < waiting_.size(); ++i) {
        if (waiting_[i].opId != opId) continue;
        const QString hostFp = waiting_[i].hostFp, hubId = waiting_[i].hub;
        // The owner's move started on a host elsewhere: which servers cannot follow.
        if (state == QLatin1String("stored") && waiting_[i].op == QLatin1String("move")) moveStartedFrom(waiting_[i], obj);
        if (state == QLatin1String("stored")) waiting_.removeAt(i);
        else if (state == QLatin1String("refused")) refuseOrExpire(i, WaitingOp::State::Refused, moveErrorWord(obj));
        else if (state == QLatin1String("expired")) refuseOrExpire(i, WaitingOp::State::Expired, QString());
        else return;
        saveSoon();
        emit waitingChanged();
        followMoved(hostFp, hubId, obj);
        return;
    }
}

void HubController::followMoved(const QString& hostFp, const QString& hubId, const QJsonObject& obj) {
    // MOVED names the new host (M8; "" for this server). That word is the old host's, passed on unsigned, and acts go by
    // this server's rows anyway: what is held follows only when this server's list names the hub there (adoptMoves()),
    // never on the answer alone (review: a hub's host could otherwise point its members' acts at a server of its choosing).
    if (errorWord(obj.value(QLatin1String("error"))) != QLatin1String("MOVED") || !obj.value(QLatin1String("newHostFp")).isString()) return;
    const QString newFp = ownOrFp(obj.value(QLatin1String("newHostFp")).toString());
    if (!isHostFp(newFp) || newFp == hostFp || !model::ids::isHexId(hubId)) return;
    refresh();
}

void HubController::unsend(const QString& opId) {
    for (int i = 0; i < waiting_.size(); ++i) {
        const WaitingOp w = waiting_[i];
        if (w.opId != opId) continue;

        // Failed already: nothing is out there to take back. Offline: gone here now, taken back once connected (finding 12).
        if (w.state == WaitingOp::State::Expired || w.state == WaitingOp::State::Refused || !connected_) {
            waiting_.removeAt(i);
            if (w.state != WaitingOp::State::Expired && w.state != WaitingOp::State::Refused && unsend_.size() < kWaitingMax)
                unsend_.append(w);
            saveSoon();
            emit waitingChanged();
            return;
        }
        send(MAGIC_HUB_UNSEND, QJsonObject{ { "hostFp", w.hostFp }, { "hub", w.hub }, { "opId", w.opId } });
        return;
    }
}

void HubController::retry(const QString& opId) {
    for (WaitingOp& w : waiting_) {
        if (w.opId != opId || (w.state != WaitingOp::State::Expired && w.state != WaitingOp::State::Refused)) continue;
        // Only into a channel the hub has (review E-M2): a channel act's own, or one of the list's channels of the hub.
        if (!isHubAct(w.op) && !channel(w.hubKey(), w.channel)) return;
        // Its files went with the queue it waited in (or the host has them parked under ids the new act cannot reuse):
        // uploaded again first, then retryWith().
        if (!w.files.isEmpty() && w.shown()) {
            emit reuploadWanted(opId);
            return;
        }
        WaitingOp again = w;
        again.opId = newId();
        again.timeMs = now();
        again.queuedMs = again.timeMs;
        again.state = WaitingOp::State::Sending;
        again.retried = true;
        again.error.clear();
        if (!sign(again)) return;
        w = again;
        saveSoon();
        if (connected_) send(MAGIC_HUB_OP, opBody(w));
        if (!expiryTimer_->isActive()) expiryTimer_->start();
        emit waitingChanged();
        return;
    }
}

void HubController::retryWith(const QString& opId, const QString& typed, const QVector<FileRef>& files) {
    const QString text = typed.trimmed();
    if (text.isEmpty() || !textFits(text) || !filesFit(files)) return;
    for (WaitingOp& w : waiting_) {
        if (w.opId != opId || !w.shown() || (w.state != WaitingOp::State::Expired && w.state != WaitingOp::State::Refused)) continue;
        if (!channel(w.hubKey(), w.channel)) return;
        WaitingOp again = w;
        again.opId = newId();
        again.text = text;
        again.files = files;
        again.timeMs = now();
        again.queuedMs = again.timeMs;
        again.state = WaitingOp::State::Sending;
        again.retried = true;
        again.error.clear();
        if (!sign(again)) return;
        w = again;
        saveSoon();
        if (connected_) send(MAGIC_HUB_OP, opBody(w));
        if (!expiryTimer_->isActive()) expiryTimer_->start();
        emit waitingChanged();
        return;
    }
}

QVector<WaitingOp> HubController::waitingPosts(const QString& key, const QString& channelId) const {
    QVector<WaitingOp> out;
    for (const WaitingOp& w : waiting_)
        if (w.op == QLatin1String("post") && w.hubKey() == key && w.channel == channelId) out.append(w);
    return out;
}

const WaitingOp* HubController::waitingOp(const QString& opId) const {
    for (const WaitingOp& w : waiting_)
        if (w.opId == opId) return &w;
    return nullptr;
}

void HubController::setWaitingForTest(const QVector<WaitingOp>& ops) {
    waiting_ = ops;
    emit waitingChanged();
}

void HubController::expireOld() {
    bool changed = false;
    const qint64 t = now();
    for (int i = waiting_.size() - 1; i >= 0; --i)
        if (waiting_[i].state == WaitingOp::State::Queued && waiting_[i].queuedMs > 0 && t - waiting_[i].queuedMs > kQueueLifeMs) {
            refuseOrExpire(i, WaitingOp::State::Expired, QString());
            changed = true;
        }
    if (!changed) return;
    saveSoon();
    emit waitingChanged();
}

void HubController::join(const QString& key) {
    const Hub* h = hub(key);
    if (!h || h->joined || !connected_) return;
    for (Hub& x : hubs_)
        if (x.key() == key) x.joining = true;
    send(MAGIC_HUB_JOIN, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub } });
    emit hubsChanged();
}

void HubController::leave(const QString& key) {
    const Hub* h = hub(key);
    if (!h || !h->joined || !connected_) return;
    send(MAGIC_HUB_LEAVE, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub } });
}

// --- Pins and threads (protocol 65) --------------------------------------------------------------------------

QVector<Post> HubController::takeListPage(const QJsonArray& list, QHash<QString, Check>& checks, int max) {
    QVector<Post> out;
    QSet<QString> seen;
    for (const QJsonValue& v : list) {
        if (out.size() >= max) break;
        auto p = parsePost(v.toObject());
        // Main posts only, never one deleted or taken down, each once.
        if (!p || p->isReply() || p->deleted || p->removed || seen.contains(p->postId)) continue;
        seen.insert(p->postId);
        p->authorFp = ownOrFp(p->authorFp);
        const Verdict verdict = verifyPost(*p);
        stripForgedEdit(*p, verdict);
        checks.insert(p->postId, verdict.check);
        out.append(*p);
    }
    return out;
}

void HubController::setPinsShown(bool shown) {
    if (pins_.shown == shown) return;
    if (!shown) {
        pins_ = ListState();
        return;
    }
    pins_.shown = true;
    fetchPins();
}

void HubController::setThreadsShown(bool shown) {
    if (threads_.shown == shown) return;
    if (!shown) {
        threads_ = ListState();
        return;
    }
    threads_.shown = true;
    fetchThreads();
}

void HubController::fetchPins() {
    const Hub* h = hub(openHub_);
    if (!h || !connected_ || !pins_.shown) return;
    // One page at a time: asked again meanwhile, it is asked once more when the one on its way is in (review 1).
    if (pins_.pending) {
        pins_.dirty = true;
        return;
    }
    pins_.pending = true;
    pins_.dirty = false;
    pins_.asked = 0;
    ++pinsInFlight_;
    send(MAGIC_HUB_PINS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ }, { "offset", 0 } });
}

void HubController::loadMorePins() {
    const Hub* h = hub(openHub_);
    if (!h || !connected_ || !pins_.shown || pins_.pending || pins_.dirty || !pins_.more) return;
    pins_.pending = true;
    pins_.asked = pins_.next;
    ++pinsInFlight_;
    send(MAGIC_HUB_PINS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ },
                                      { "offset", int(pins_.next) } });
}

void HubController::onPins(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    // Only the newest answer counts: one asked before the page closed and opened again is older.
    if (pinsInFlight_ > 0) --pinsInFlight_;
    if (pinsInFlight_ > 0) return;
    if (key != openHub_ || obj.value(QLatin1String("channel")).toString() != openChannel_ || !pins_.pending || !pins_.shown) return;
    pins_.pending = false;

    // Asked again meanwhile (a pin, an unpin, a post gone): this answer may be stale; the first page again instead.
    if (pins_.dirty) {
        fetchPins();
        return;
    }
    if (!ok(obj)) {
        pins_.failed = true;
        pins_.loaded = true;
        emit pinsChanged();
        return;
    }
    takeHosts(key, obj);
    takeCards(key, obj.value(QLatin1String("cards")).toArray());

    // A first page replaces what was held; a later one adds to it.
    const bool first = pins_.asked == 0;
    QHash<QString, Check> checks = first ? QHash<QString, Check>() : pins_.checks;
    QVector<Post> page = takeListPage(obj.value(QLatin1String("posts")).toArray(), checks, kPinsMax);
    if (first) pins_.posts.clear();
    for (const Post& p : std::as_const(page)) {
        if (pins_.posts.size() >= kPinsMax) break;
        if (std::none_of(pins_.posts.begin(), pins_.posts.end(), [&](const Post& x) { return x.postId == p.postId; })) pins_.posts.append(p);
    }
    pins_.checks = checks;
    // The next page from where this one ended, as the host counts (offset + posts.size()).
    pins_.next = pins_.asked + std::min<qint64>(obj.value(QLatin1String("posts")).toArray().size(), kPinsMax);
    pins_.more = obj.value(QLatin1String("more")).toBool() && pins_.posts.size() < kPinsMax && !page.isEmpty();
    pins_.loaded = true;
    pins_.failed = false;
    emit pinsChanged();
}

void HubController::fetchThreads() {
    const Hub* h = hub(openHub_);
    if (!h || !connected_ || !threads_.shown) return;
    if (threads_.pending) {
        threads_.dirty = true;
        return;
    }
    threads_.pending = true;
    threads_.dirty = false;
    threads_.asked = 0;
    ++threadsInFlight_;
    send(MAGIC_HUB_THREADS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ }, { "limit", kThreadsPage } });
}

void HubController::loadMoreThreads() {
    const Hub* h = hub(openHub_);
    if (!h || !connected_ || !threads_.shown || threads_.pending || threads_.dirty || !threads_.more || threads_.posts.isEmpty()) return;
    threads_.pending = true;
    threads_.asked = threads_.posts.last().repliesLast;
    ++threadsInFlight_;
    send(MAGIC_HUB_THREADS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ },
                                         { "before", double(threads_.asked) }, { "limit", kThreadsPage } });
}

void HubController::onThreads(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    if (threadsInFlight_ > 0) --threadsInFlight_;
    if (threadsInFlight_ > 0) return;
    if (key != openHub_ || obj.value(QLatin1String("channel")).toString() != openChannel_ || !threads_.pending || !threads_.shown) return;
    threads_.pending = false;
    if (threads_.dirty) {
        fetchThreads();
        return;
    }
    threads_.loaded = true;
    if (!ok(obj)) {
        threads_.failed = true;
        emit threadsChanged();
        return;
    }
    threads_.failed = false;
    takeHosts(key, obj);
    takeCards(key, obj.value(QLatin1String("cards")).toArray());

    // A first page replaces what was held; a later one adds to it.
    const bool first = threads_.asked == 0;
    if (first) {
        threads_.posts.clear();
        threads_.checks.clear();
    }
    const QVector<Post> page = takeListPage(obj.value(QLatin1String("roots")).toArray(), threads_.checks, kThreadsPage);
    for (const Post& p : page) {
        if (p.replies <= 0 || threads_.posts.size() >= kPostsKept) continue;
        if (std::none_of(threads_.posts.begin(), threads_.posts.end(), [&](const Post& x) { return x.postId == p.postId; })) threads_.posts.append(p);
    }
    threads_.more = obj.value(QLatin1String("more")).toBool() && !page.isEmpty() && threads_.posts.size() < kPostsKept;
    emit threadsChanged();
}

void HubController::dropLists(bool keepShown) {
    const bool pinsShown = keepShown && pins_.shown, threadsShown = keepShown && threads_.shown;
    pins_ = ListState();
    threads_ = ListState();
    pins_.shown = pinsShown;
    threads_.shown = threadsShown;
}

void HubController::setMembersShown(bool shown) {
    membersShown_ = shown;
    if (!shown || !isOpen()) return;
    const MembersState& m = members(openHub_);
    if (m.stale || (!m.complete && !membersPending_.contains(openHub_))) fetchMembers(openHub_);
}

void HubController::reloadOpen() {
    if (!isOpen()) return;
    fetchNewest();
    fetchMembers(openHub_);
    if (pins_.shown) fetchPins();
    if (threads_.shown) fetchThreads();
    if (!threadRoot_.isEmpty()) fetchThread(0);
}

void HubController::reloadHeld() {
    if (reloadHub_.isEmpty() || reloadHub_ != openHub_) {
        reloadHub_.clear();
        return;
    }

    // A page asked for before the removal answers first (it may still hold what went); a few waits at most.
    if ((historyPending_ || repliesPending_) && ++reloadWaits_ <= 25) {
        reloadTimer_->start();
        return;
    }
    reloadHub_.clear();

    // The open channel's posts, the open thread's replies, the pins and threads lists: dropped and asked for again.
    posts_.clear();
    checks_.clear();
    more_ = false;
    historyFailed_ = false;
    replies_.clear();
    replyChecks_.clear();
    repliesMore_ = false;
    dropLists(true);
    fetchNewest();
    if (!threadRoot_.isEmpty()) fetchThread(0);
    if (pins_.shown) fetchPins();
    if (threads_.shown) fetchThreads();

    // A search of the hub may list what went: asked again from its first page.
    if (search_.request.valid() && (search_.loaded || search_.pending)) search(search_.request);
    emit postsChanged();
    emit threadChanged();
    emit pinsChanged();
    emit threadsChanged();
}

bool HubController::ranksKnown(const QString& key) const {
    if (membersPending_.contains(key)) return true;
    const auto it = members_.constFind(key);
    return it != members_.constEnd() && (it->complete || it->ranksOnly || !it->order.isEmpty());
}

void HubController::fetchRanks(const QString& key) {
    const Hub* h = hub(key);
    if (!h || !h->joined || !connected_ || ranksKnown(key)) return;
    MembersState& m = members_[key];
    m.ranksOnly = true;
    m.failed = false;
    membersPending_.insert(key, 0);
    send(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "offset", 0 }, { "limit", kMembersPage } });
}

std::optional<Post> HubController::heldPost(const QString& postId) const {
    for (const Post& p : posts_)
        if (p.postId == postId) return p;
    for (const Post& p : replies_)
        if (p.postId == postId) return p;
    if (threadRootPost_ && threadRootPost_->postId == postId) return threadRootPost_;
    return std::nullopt;
}

std::optional<Post> HubController::findPost(const QString& postId) const {
    for (const Post& p : posts_)
        if (p.postId == postId) return p;
    if (threadRootPost_ && threadRootPost_->postId == postId) return threadRootPost_;
    for (const Post& p : replies_)
        if (p.postId == postId) return p;
    for (const ListState* list : { &pins_, &threads_ })
        for (const Post& p : list->posts)
            if (p.postId == postId) return p;
    // A post the open search found (a reply's root opens its thread from here too), only one that verifies.
    for (const Found& f : search_.found)
        if (f.post.postId == postId && f.channel == openChannel_ && searchCheckOf(postId) == Check::Valid) return f.post;
    return std::nullopt;
}

bool HubController::openThread(const QString& rootPostId) {
    if (!isOpen()) return false;
    const auto root = findPost(rootPostId);
    if (!root || root->isReply() || root->deleted || root->removed) return false;
    if (threadRoot_ == rootPostId) return true;
    threadRoot_ = rootPostId;
    threadRootPost_ = root;
    threadRootCheck_ = verifyPost(*root).check;
    replies_.clear();
    replyChecks_.clear();
    repliesMore_ = false;
    fetchThread(0);
    emit threadChanged();
    return true;
}

void HubController::closeThread() {
    if (threadRoot_.isEmpty()) return;
    threadRoot_.clear();
    threadRootPost_.reset();
    threadRootCheck_ = Check::NoCard;
    replies_.clear();
    replyChecks_.clear();
    repliesMore_ = false;
    repliesPending_ = false;
    emit threadChanged();
}

void HubController::fetchThread(qint64 before) {
    const Hub* h = hub(openHub_);
    if (!h || !connected_ || threadRoot_.isEmpty()) return;
    repliesPending_ = true;
    repliesBefore_ = before;
    QJsonObject body{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "channel", openChannel_ }, { "thread", threadRoot_ }, { "limit", kHistoryPage } };
    if (before > 0) body["before"] = double(before);
    send(MAGIC_HUB_HISTORY, body);
}

void HubController::loadOlderReplies() {
    if (repliesPending_ || !repliesMore_ || replies_.isEmpty()) return;
    fetchThread(replies_.firstKey());
}

void HubController::onThreadHistory(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    if (key != openHub_ || obj.value(QLatin1String("channel")).toString() != openChannel_
        || obj.value(QLatin1String("thread")).toString() != threadRoot_ || threadRoot_.isEmpty())
        return;
    repliesPending_ = false;
    if (!ok(obj)) {
        // The root is gone (deleted, removed, or no main post): the thread closes; anything else keeps what is held.
        if (errorWord(obj.value(QLatin1String("error"))) == QLatin1String("NOT_FOUND")) closeThread();
        else emit threadChanged();
        return;
    }
    takeHosts(key, obj);
    takeCards(key, obj.value(QLatin1String("cards")).toArray());
    const QJsonArray list = obj.value(QLatin1String("posts")).toArray();
    int taken = 0;
    for (const QJsonValue& v : list) {
        if (++taken > kHistoryPage) break;
        if (auto p = parsePost(v.toObject()); p && p->thread == threadRoot_) takeReply(std::move(*p), false);
    }
    if (repliesBefore_ != 0 || replies_.size() <= list.size()) repliesMore_ = obj.value(QLatin1String("more")).toBool();
    while (replies_.size() > kRepliesKept) {
        replyChecks_.remove(replies_.firstKey());
        replies_.remove(replies_.firstKey());
        repliesMore_ = true;
    }
    // The root's checks again with the cards this page brought.
    if (threadRootPost_) threadRootCheck_ = verifyPost(*threadRootPost_).check;
    emit threadChanged();
}

bool HubController::takeReply(Post post, bool fromEvent) {
    post.authorFp = ownOrFp(post.authorFp);
    settle(openHub_, post.postId);
    if (post.removed) {
        const bool had = replies_.contains(post.seq);
        replies_.remove(post.seq);
        replyChecks_.remove(post.seq);
        return had;
    }
    if (fromEvent) {
        markMine(post);
    } else {
        for (const Reaction& r : post.reactions) {
            const QString mark = openHub_ + QLatin1Char('|') + post.postId + QLatin1Char('|') + r.emoji;
            if (r.mine && myReactions_.size() < 10000) myReactions_.insert(mark);
            else if (!r.mine) myReactions_.remove(mark);
        }
    }

    // As posts are: only what verifies is applied (finding 10).
    const Verdict verdict = verifyPost(post);
    std::optional<std::pair<Post, Check>> held;
    if (const auto it = replies_.constFind(post.seq); it != replies_.constEnd()) held = std::make_pair(*it, replyChecks_.value(post.seq));
    auto merged = merge(held, post, verdict);
    if (!merged) {
        const bool had = held.has_value();
        replies_.remove(post.seq);
        replyChecks_.remove(post.seq);
        return had;
    }
    merged->first.reactions = post.reactions;
    replies_.insert(post.seq, merged->first);
    replyChecks_.insert(post.seq, merged->second);
    return true;
}

void HubController::onReplyEvent(const QString& key, const QString& channelId, Post post, const QJsonObject& root) {
    settle(key, post.postId);
    if (key != openHub_ || channelId != openChannel_) return;

    // The root's summary as the host counts it (host-trusted, like reaction counts).
    const QString rootId = root.value(QLatin1String("postId")).toString();
    if (rootId == post.thread) {
        const QJsonObject replies = root.value(QLatin1String("replies")).toObject();
        const qint64 count = replies.value(QLatin1String("count")).toInteger(-1);
        const qint64 last = replies.value(QLatin1String("last")).toInteger(0);
        if (count >= 0 && count <= 1000000 && last >= 0) setRootReplies(rootId, int(count), last);
    }

    // The open thread's reply: in place, or added at the end.
    if (post.thread != threadRoot_) return;
    const qint64 seq = post.seq;
    const bool added = !replies_.contains(seq);
    const bool changed = takeReply(std::move(post), true);
    while (replies_.size() > kRepliesKept) {
        replyChecks_.remove(replies_.firstKey());
        replies_.remove(replies_.firstKey());
        repliesMore_ = true;
    }
    if (changed) emit replyChanged(seq, added && replies_.contains(seq));
}

void HubController::setRootReplies(const QString& postId, int count, qint64 last) {
    for (auto it = posts_.begin(); it != posts_.end(); ++it)
        if (it->postId == postId && (it->replies != count || it->repliesLast != last)) {
            it->replies = count;
            it->repliesLast = last;
            emit postChanged(it.key(), false);
        }
    if (threadRootPost_ && threadRootPost_->postId == postId) {
        threadRootPost_->replies = count;
        threadRootPost_->repliesLast = last;
    }

    // The threads list: the root first now, its line new; one not listed yet comes with the next fetch.
    if (!threads_.loaded) return;
    for (int i = 0; i < threads_.posts.size(); ++i) {
        if (threads_.posts[i].postId != postId) continue;
        Post p = threads_.posts.takeAt(i);
        p.replies = count;
        p.repliesLast = last;
        if (count > 0) threads_.posts.prepend(p);
        emit threadsChanged();
        return;
    }
    if (const auto p = findPost(postId); p && count > 0 && threads_.posts.size() < kPostsKept) {
        Post fresh = *p;
        fresh.replies = count;
        fresh.repliesLast = last;
        threads_.checks.insert(postId, verifyPost(fresh).check);
        threads_.posts.prepend(fresh);
        emit threadsChanged();
    }
}

QVector<WaitingOp> HubController::waitingReplies() const {
    QVector<WaitingOp> out;
    if (threadRoot_.isEmpty()) return out;
    for (const WaitingOp& w : waiting_)
        if (w.op == QLatin1String("reply") && w.hubKey() == openHub_ && w.channel == openChannel_ && w.thread == threadRoot_) out.append(w);
    return out;
}

void HubController::onOut(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    const Hub* h = hub(key);
    // Only out of a hub joined: a late or repeated one says nothing.
    if (!h || !h->joined) return;
    // Protocol 68: moved, to a host this server has no link to (M5), so it left the hub.
    const QString word = obj.value(QLatin1String("reason")).toString();
    const QString reason = word == QLatin1String("banned") ? QStringLiteral("banned")
                         : word == QLatin1String("moved") ? QStringLiteral("moved") : QStringLiteral("removed");
    const QString name = h->name;
    for (Hub& x : hubs_)
        if (x.key() == key) x.joined = false;
    if (key == openHub_) close();
    members_.remove(key);

    // What waited for that hub goes nowhere now (its home server dropped it too): posts and replies show Not sent, the
    // rest goes; nothing is sent again.
    bool changed = false;
    for (int i = waiting_.size() - 1; i >= 0; --i) {
        if (waiting_[i].hubKey() != key) continue;
        changed = true;
        if (waiting_[i].shown()) {
            waiting_[i].state = WaitingOp::State::Refused;
            waiting_[i].error = reason == QLatin1String("banned") ? QStringLiteral("BANNED")
                              : reason == QLatin1String("moved") ? QStringLiteral("MOVED") : QStringLiteral("NOT_MEMBER");
        } else {
            waiting_.removeAt(i);
        }
    }
    if (changed) {
        saveSoon();
        emit waitingChanged();
    }
    emit outOfHub(name, reason);
    emit hubsChanged();
    refresh();
}

// --- Moderation, roles and channels (protocol 65) ------------------------------------------------------------

QString HubController::wireFp(const QString& fp) const {
    return fp.isEmpty() ? ownFingerprint() : fp;
}

HubController::ActError HubController::reply(const QString& typed, const QVector<FileRef>& files) {
    const QString text = typed.trimmed();
    if (text.isEmpty()) return ActError::Empty;
    if (!textFits(text)) return ActError::TooLong;
    if (!filesFit(files)) return ActError::Full;
    if (threadRoot_.isEmpty() || !threadRootPost_) return ActError::NotFound;
    // Every member replies in threads, announcement channels too (E6).
    WaitingOp w;
    w.channel = openChannel_;
    w.op = QStringLiteral("reply");
    w.postId = newId();
    w.thread = threadRoot_;
    w.text = text;
    w.files = files;
    return actIn(openHub_, w);
}

HubController::ActError HubController::removeOther(const QString& postId) {
    const auto p = findPost(postId);
    if (!p || p->deleted || p->removed) return ActError::NotFound;
    if (isSelf(p->authorFp, p->authorId) || !mayRemovePost(myRank(openHub_), rankOf(openHub_, p->authorFp, p->authorId)))
        return ActError::NotAllowed;
    return act(QStringLiteral("remove"), postId, QString(), QString());
}

HubController::ActError HubController::setPinned(const QString& postId, bool on) {
    const auto p = findPost(postId);
    if (!p || p->deleted || p->removed || p->isReply()) return ActError::NotFound;
    if (!mayPin(myRank(openHub_))) return ActError::NotAllowed;
    if (on && pins_.loaded && !pins_.more && pins_.posts.size() >= kPinsMax) return ActError::Full;
    return act(on ? QStringLiteral("pin") : QStringLiteral("unpin"), postId, QString(), QString());
}

HubController::ActError HubController::setRank(const QString& key, const QString& fp, const QString& userId, Rank to) {
    if (!model::ids::isUserId(userId) || isSelf(fp, userId)) return ActError::NotAllowed;
    if (!maySetRank(myRank(key), rankOf(key, fp, userId), to)) return ActError::NotAllowed;
    // At most kRoleHoldersMax admins and moderators (E1): the host says so too.
    if (to != Rank::Member && rankOf(key, fp, userId) == Rank::Member) {
        int holders = 0;
        for (const Rank r : members(key).roles) holders += r == Rank::Admin || r == Rank::Moderator ? 1 : 0;
        if (holders >= kRoleHoldersMax) return ActError::Full;
    }
    WaitingOp w;
    w.op = QStringLiteral("role");
    w.targetFp = wireFp(ownOrFp(fp));
    w.targetId = userId;
    w.role = rankWord(to);
    return actIn(key, w);
}

HubController::ActError HubController::kick(const QString& key, const QString& fp, const QString& userId) {
    if (!model::ids::isUserId(userId) || isSelf(fp, userId) || !mayKick(myRank(key), rankOf(key, fp, userId))) return ActError::NotAllowed;
    WaitingOp w;
    w.op = QStringLiteral("kick");
    w.targetFp = wireFp(ownOrFp(fp));
    w.targetId = userId;
    return actIn(key, w);
}

HubController::ActError HubController::ban(const QString& key, const QString& fp, const QString& userId, bool removePosts) {
    if (!model::ids::isUserId(userId) || isSelf(fp, userId) || !mayBan(myRank(key), rankOf(key, fp, userId))) return ActError::NotAllowed;
    WaitingOp w;
    w.op = QStringLiteral("ban");
    w.targetFp = wireFp(ownOrFp(fp));
    w.targetId = userId;
    w.removePosts = removePosts;
    return actIn(key, w);
}

HubController::ActError HubController::unban(const QString& key, const QString& fp, const QString& userId) {
    // A banned member holds no rank any more: admins and up lift bans.
    if (!model::ids::isUserId(userId) || !mayBan(myRank(key), Rank::Member)) return ActError::NotAllowed;
    WaitingOp w;
    w.op = QStringLiteral("unban");
    w.targetFp = wireFp(ownOrFp(fp));
    w.targetId = userId;
    return actIn(key, w);
}

HubController::ActError HubController::channelAct(const QString& key, const QString& sub, const QString& channelId, const QString& name,
                                                  const QString& type, int position) {
    if (!mayEditChannels(key)) return ActError::NotAllowed;
    WaitingOp w;
    w.op = QStringLiteral("channel");
    w.sub = sub;
    w.targetChannel = sub == QLatin1String("add") ? QString() : channelId;
    // The name as the host keeps it, signed as sent: cleaned before it is signed.
    w.name = sub == QLatin1String("add") || sub == QLatin1String("rename") ? cleanName(name, kChannelNameMax) : QString();
    w.type = sub == QLatin1String("add") ? type : QString();
    w.position = sub == QLatin1String("move") || (sub == QLatin1String("add") && position >= 0) ? std::clamp(position, 0, 10000) : -1;
    if (sub == QLatin1String("add") && !kindOf(w.type)) return ActError::NotAllowed;
    if ((sub == QLatin1String("add") || sub == QLatin1String("rename")) && w.name.isEmpty()) return ActError::Empty;
    if (sub != QLatin1String("add") && !channel(key, channelId)) return ActError::NotFound;
    if (sub != QLatin1String("add") && sub != QLatin1String("rename") && sub != QLatin1String("remove") && sub != QLatin1String("move"))
        return ActError::NotAllowed;
    return actIn(key, w);
}

void HubController::operatorChannel(const QJsonObject& body) {
    send(MAGIC_HUB_CHANNEL, body);
}

// --- Search (protocol 66) ------------------------------------------------------------------------------------

void HubController::search(const SearchRequest& request) {
    const Hub* h = hub(openHub_);
    if (!h || !request.valid()) {
        clearSearch();
        return;
    }
    search_ = SearchState();
    search_.request = request;
    askSearch(0);
    emit searchChanged();
}

void HubController::loadMoreSearch() {
    if (search_.pending || !search_.more || !search_.loaded || search_.found.size() >= kSearchKept || search_.next >= kSearchReach) return;
    askSearch(search_.next);
}

void HubController::askSearch(int offset) {
    const Hub* h = hub(openHub_);
    if (!h) return;
    // The host reaches the 500th result at most (offset + limit <= 500).
    const int limit = std::min(kSearchPage, kSearchReach - offset);
    QJsonObject body = searchBody(h->hostFp, h->hub, search_.request, offset);
    if (body.isEmpty() || limit <= 0) return;
    body["limit"] = limit;
    search_.asked = offset;
    ++searchGeneration_;
    searchRetries_ = 0;
    if (!connected_) {
        // Said at once: nothing goes while the connection is away.
        search_.pending = false;
        search_.loaded = true;
        (offset > 0 ? search_.moreError : search_.error) = QStringLiteral("DISCONNECTED");
        if (offset > 0) {
            search_.more = false;
            emit searchChanged();
        }
        return;
    }
    search_.pending = true;

    // One search on the wire at a time: asked again meanwhile, the newest waits for its answer and goes then.
    if (searchWire_) {
        searchQueued_ = body;
        return;
    }
    searchWire_ = true;
    searchWireBody_ = body;
    send(MAGIC_HUB_SEARCH, body);
}

void HubController::clearSearch() {
    const bool had = search_.loaded || search_.pending || search_.request.valid();
    search_ = SearchState();
    // An answer still on its way is discarded when it comes; nothing waits behind it, no retry either.
    searchQueued_ = QJsonObject();
    ++searchGeneration_;
    if (had) emit searchChanged();
}

void HubController::onSearch(const QJsonObject& obj) {
    // The answer to the search on the wire only: its hub, and the offset it asked for.
    if (!searchWire_) return;
    const QString hostFp = obj.value(QLatin1String("hostFp")).toString(), hubId = obj.value(QLatin1String("hub")).toString();
    if (hostFp != searchWireBody_.value(QLatin1String("hostFp")).toString() || hubId != searchWireBody_.value(QLatin1String("hub")).toString())
        return;
    // The one search on the wire answered with another page than asked: taken as a failure, never waited on (review 7).
    const bool wrongPage = obj.contains(QLatin1String("offset"))
                        && obj.value(QLatin1String("offset")).toInt(-1) != searchWireBody_.value(QLatin1String("offset")).toInt();
    searchWire_ = false;
    const QJsonObject asked = searchWireBody_;
    searchWireBody_ = QJsonObject();

    // Typed over (or paged on) meanwhile: this answer is stale, the newest goes now.
    if (!searchQueued_.isEmpty()) {
        const QJsonObject next = searchQueued_;
        searchQueued_ = QJsonObject();
        searchWire_ = true;
        searchWireBody_ = next;
        send(MAGIC_HUB_SEARCH, next);
        return;
    }
    const QString key = hubKey(hostFp, hubId);
    const Hub* h = hub(openHub_);
    const QJsonObject current = h ? searchBody(h->hostFp, h->hub, search_.request, search_.asked) : QJsonObject();
    const auto same = [&](const char* field) { return asked.value(QLatin1String(field)) == current.value(QLatin1String(field)); };
    if (key != openHub_ || !search_.pending || current.isEmpty()
        || !(same("text") && same("channel") && same("author") && same("has") && same("before") && same("after") && same("offset")))
        return;

    // The host's index still building (first search of a hub) or its budget spent: asked again after the time it names,
    // the page still "searching", a few times at most; a newer search meanwhile cancels it.
    if (!wrongPage && !ok(obj) && errorWord(obj.value(QLatin1String("error"))) == QLatin1String("RATE_LIMITED")
        && searchRetries_ < kSearchRetries) {
        ++searchRetries_;
        const int seconds = std::clamp(obj.value(QLatin1String("retryAfterSeconds")).toInt(2), 1, 30);
        QTimer::singleShot(seconds * 1000, this, [this, asked, generation = searchGeneration_] {
            if (generation != searchGeneration_ || !search_.pending || !connected_) return;
            if (searchWire_) {
                searchQueued_ = asked;
                return;
            }
            searchWire_ = true;
            searchWireBody_ = asked;
            send(MAGIC_HUB_SEARCH, asked);
        });
        return;
    }
    searchRetries_ = 0;
    search_.pending = false;
    search_.loaded = true;
    if (!ok(obj) || wrongPage) {
        const QString error = wrongPage ? QString() : errorWord(obj.value(QLatin1String("error")));
        const QString word = error.isEmpty() ? QStringLiteral("SERVER_ERROR") : error;
        // A later page's failure keeps what was found; the first page's says it instead of results.
        if (search_.asked > 0) {
            search_.moreError = word;
        } else {
            search_.error = word;
            search_.found.clear();
            search_.checks.clear();
        }
        search_.more = false;
        emit searchChanged();
        return;
    }
    search_.error.clear();
    search_.moreError.clear();

    takeHosts(key, obj);
    SearchPage page = parseSearch(obj, search_.request.channel);
    for (const Card& c : std::as_const(page.cards)) addCard(key, c);
    if (search_.asked == 0) {
        search_.found.clear();
        search_.checks.clear();
    }
    for (Found& f : page.found) {
        if (search_.found.size() >= kSearchKept) break;
        f.post.authorFp = ownOrFp(f.post.authorFp);
        // Only a channel of this hub (the post's signature names it).
        if (!channel(key, f.channel)) continue;
        if (std::any_of(search_.found.begin(), search_.found.end(), [&](const Found& x) { return x.post.postId == f.post.postId; })) continue;
        // Only what verifies is shown, in the channel the post is in (its signature names it); a forged edit is not.
        const Verdict verdict = verifyPostIn(key, f.channel, f.post);
        stripForgedEdit(f.post, verdict);
        search_.checks.insert(f.post.postId, verdict.check);
        search_.found.append(f);
    }
    search_.total = page.total;
    // The next page from where this one ended, as the host counts (offset + posts.size(), at most the page asked).
    search_.next = search_.asked + std::min(page.taken, asked.value(QLatin1String("limit")).toInt(kSearchPage));
    search_.more = page.more && page.taken > 0 && search_.next < kSearchReach && search_.found.size() < kSearchKept;
    emit searchChanged();
}

// --- Moves (protocol 68) -------------------------------------------------------------------------------------

HubController::ActError HubController::move(const QString& key, const QString& targetFp) {
    const Hub* h = hub(key);
    if (!h || !h->joined) return ActError::NotFound;
    if (!isOwner(key)) return ActError::NotAllowed;
    if (h->moving) return ActError::Moving;

    // One of the hub's servers as the wire names it (this server's own fingerprint for itself), never its host.
    const QString target = wireFp(ownOrFp(targetFp));
    if (!isFingerprint(target) || target == wireFp(h->hostFp)) return ActError::NotAllowed;
    WaitingOp w;
    w.op = QStringLiteral("move");
    w.targetFp = target;
    return actIn(key, w);
}

void HubController::moveStartedFrom(const WaitingOp& op, const QJsonObject& obj) {
    // Servers of the hub with no link to the target, as the wire names them (64 hex): this server's own read as empty.
    QStringList unlinked;
    for (const QJsonValue& v : obj.value(QLatin1String("unlinked")).toArray()) {
        const QString fp = v.toString();
        if (!isFingerprint(fp) || unlinked.size() >= kServersMax || unlinked.contains(ownOrFp(fp))) continue;
        unlinked << ownOrFp(fp);
    }
    emit moveStarted(op.hubKey(), op.targetFp, unlinked);
}

HubController::ActError HubController::cancelMove(const QString& key) {
    const Hub* h = hub(key);
    if (!h || !h->joined || !h->moving) return ActError::NotFound;
    if (!isOwner(key)) return ActError::NotAllowed;
    WaitingOp w;
    w.op = QStringLiteral("movecancel");
    return actIn(key, w);
}

void HubController::takeHosts(const QString& key, const QJsonObject& obj) {
    // Absent: the page holds nothing signed for a former host; what is held stays.
    if (!obj.contains(QLatin1String("hosts"))) return;
    const Hub* h = hub(key);
    if (!h) return;
    const QByteArray current = hostKey(*h);
    const QJsonValue raw = obj.value(QLatin1String("hosts"));

    // The same chain under the same host key is checked once.
    const QByteArray stamp = QJsonDocument(raw.toArray()).toJson(QJsonDocument::Compact) + '|' + current.toHex();
    if (chainSeen_.value(key) == stamp) return;

    // Nothing of a chain that fails is believed: its posts and cards stay quiet rows (M8).
    const auto hosts = parseHosts(raw);
    const auto keys = hosts ? verifyHostChain(h->hub, *hosts, current) : std::nullopt;
    if (!keys) return;
    chainSeen_.insert(key, stamp);
    if (formerHosts_.contains(key) && formerHosts_.value(key) == *keys) return;
    formerHosts_.insert(key, *keys);

    // Cards checked before under no key, or another, are checked again; the open channel's posts too.
    cardOk_.clear();
    if (key == openHub_) recheck();

    // A move the list named without proof is followed once this chain names the old host (review E-M2).
    adoptProven(key);
}

void HubController::onMoved(const QJsonObject& obj) {
    const QString oldFp = ownOrFp(obj.value(QLatin1String("oldHostFp")).toString());
    const QString newFp = ownOrFp(obj.value(QLatin1String("newHostFp")).toString());
    const QString hubId = obj.value(QLatin1String("hub")).toString();
    if (!isHostFp(oldFp) || !isHostFp(newFp) || !model::ids::isHexId(hubId) || oldFp == newFp) return;

    // A hub not held under the old host (a late or repeated word): the list says where it is.
    const QString oldKey = hubKey(oldFp, hubId);
    if (!hub(oldKey)) {
        refresh();
        return;
    }
    // The new host's alias as this server's link names it, else the old host's word, never passing for another's (E-L4).
    rekey(oldFp, hubId, newFp, vouched(cleanName(obj.value(QLatin1String("newHostAlias")).toString(), kNameMax), newFp));
    emit hubMoved(oldKey, hubKey(newFp, hubId));
    refresh();
}

void HubController::adoptMoves(const QVector<Hub>& before) {
    // Where each joined hub lives now, by its id (ids are random: the same id under another host is the same hub). A moved
    // hub's members stay members (M6, M7), so only a joined entry is followed, and only an id joined under one host alone:
    // another server's hub listed under the same id must not inherit what is held for this one (review).
    QHash<QString, QString> hostOf;
    QSet<QString> listed, twice;
    for (const Hub& h : std::as_const(hubs_)) {
        listed.insert(h.key());
        if (!h.joined) continue;
        if (hostOf.contains(h.hub) && hostOf.value(h.hub) != h.hostFp) twice.insert(h.hub);
        hostOf.insert(h.hub, h.hostFp);
    }
    for (const QString& hubId : std::as_const(twice)) hostOf.remove(hubId);

    // Pairs held here (the list before, read positions, waiting acts, the open hub) for a hub now listed elsewhere.
    // The previous list's waiting pairs are looked at again: a list after it may still name the hub elsewhere.
    pendingMoves_.clear();
    QVector<QPair<QString, QString>> moved;
    const auto consider = [&](const QString& fp, const QString& hubId) {
        const auto it = hostOf.constFind(hubId);
        if (it == hostOf.constEnd() || *it == fp || listed.contains(hubKey(fp, hubId))) return;
        const QPair<QString, QString> pair{ fp, hubId };
        if (!moved.contains(pair)) moved.append(pair);
    };
    for (const Hub& h : before)
        if (h.joined) consider(h.hostFp, h.hub);
    for (auto it = reads_.constBegin(); it != reads_.constEnd(); ++it) {
        const QStringList parts = it.key().split(QLatin1Char('/'));
        if (parts.size() == 3) consider(parts[0], parts[1]);
    }
    for (const WaitingOp& w : std::as_const(waiting_)) consider(w.hostFp, w.hub);
    if (isOpen()) {
        const int slash = openHub_.indexOf(QLatin1Char('/'));
        consider(openHub_.left(slash), openHub_.mid(slash + 1));
    }

    // Followed only on proof (review E-M2): a list alone cannot tell a moved hub from another host's hub under the same id,
    // as a server that once took part in it could set up. Proof is the list before saying the hub was moving there (the
    // old host's own word, through this server), or the new host's chain, verified, naming the old host.
    for (const auto& [fp, hubId] : std::as_const(moved)) {
        const QString to = hostOf.value(hubId), newKey = hubKey(to, hubId);
        bool announced = false;
        for (const Hub& h : before)
            if (h.hostFp == fp && h.hub == hubId && h.moving && ownOrFp(h.moving->to) == to) announced = true;
        const bool chained = formerHosts_.value(newKey).contains(wireFp(fp));
        if (announced || chained) {
            rekey(fp, hubId, to, QString());
            emit hubMoved(hubKey(fp, hubId), newKey);
            continue;
        }

        // Not proven yet: nothing follows. The new host's members page brings its chain when the hub came from the old host.
        pendingMoves_.insert(newKey, fp);
        if (!members_.value(newKey).complete) fetchMembers(newKey);
        if (openHub_ == hubKey(fp, hubId)) reopen_ = { newKey, openChannel_ };
    }
}

void HubController::adoptProven(const QString& key) {
    const auto it = pendingMoves_.constFind(key);
    if (it == pendingMoves_.constEnd()) return;
    const QString oldFp = *it;
    if (!formerHosts_.value(key).contains(wireFp(oldFp))) return;

    // The old pair listed again meanwhile is no move to follow (the next list looks again).
    const Hub* h = hub(key);
    if (!h || !h->joined || hub(hubKey(oldFp, h->hub))) return;
    const QString hubId = h->hub, newFp = h->hostFp, alias = h->hostAlias;
    pendingMoves_.remove(key);
    rekey(oldFp, hubId, newFp, alias);
    emit hubMoved(hubKey(oldFp, hubId), key);

    // Its channel was open when the list named it elsewhere (and closed it): open again, unless another opened since.
    const QPair<QString, QString> reopen = std::exchange(reopen_, {});
    if (reopen.first == key && !isOpen()) open(key, reopen.second);
}

void HubController::rekey(const QString& oldFp, const QString& hubId, const QString& newFp, const QString& alias) {
    const QString from = hubKey(oldFp, hubId), to = hubKey(newFp, hubId);
    if (from == to) return;

    // The list's entry: under the new host now, not moving, its host's state not known yet (the next list says it).
    const bool listedNew = hub(to) != nullptr;
    for (int i = 0; i < hubs_.size(); ++i) {
        if (hubs_[i].key() != from) continue;
        if (listedNew) {
            hubs_.removeAt(i);
            break;
        }
        hubs_[i].hostFp = newFp;
        hubs_[i].hostAlias = alias;
        hubs_[i].moving.reset();
        hubs_[i].up = true;
        hubs_[i].since = 0;
        break;
    }

    // Members: the same people, asked again when shown. Their cards held were issued for the old host (those naming none):
    // they name it now, as the new host's pages do. A request on its way answers for the old pair: void.
    if (members_.contains(from)) {
        MembersState m = members_.take(from);
        m.stale = true;
        const QString oldWire = wireFp(oldFp);
        for (QVector<Card>& held : m.cards)
            for (Card& c : held)
                if (c.host.isEmpty()) c.host = oldWire;
        if (!members_.contains(to)) members_.insert(to, m);
    }
    membersPending_.remove(from);
    membersDirty_.remove(from);

    // The old host's chain is not the new host's: pages from there bring theirs.
    formerHosts_.remove(from);
    chainSeen_.remove(from);
    cardOk_.clear();

    // Marks kept by hub key: reactions as seen here, pictures asked for.
    const auto follow = [&](QSet<QString>& marks) {
        const QString prefix = from + QLatin1Char('|');
        QSet<QString> out;
        for (const QString& m : std::as_const(marks)) out.insert(m.startsWith(prefix) ? to + m.mid(from.size()) : m);
        marks = out;
    };
    follow(myReactions_);
    follow(picturesAsked_);

    // Read positions, in their order for the cap.
    const QString channelPrefix = from + QLatin1Char('/');
    QHash<QString, qint64> reads;
    // Held for both pairs (the new one known already): the furthest read wins, whichever the hash gives first.
    for (auto it = reads_.constBegin(); it != reads_.constEnd(); ++it) {
        const QString k = it.key().startsWith(channelPrefix) ? to + it.key().mid(from.size()) : it.key();
        reads.insert(k, std::max(reads.value(k, it.value()), it.value()));
    }
    reads_ = reads;
    for (QString& k : readOrder_)
        if (k.startsWith(channelPrefix)) k = to + k.mid(from.size());
    readOrder_.removeDuplicates();

    // Waiting acts follow the hub. Those still on their way were signed for the old host, which answers MOVED: posts and
    // replies show Not sent for Retry (signed again for the new host), the rest goes quietly.
    for (int i = waiting_.size() - 1; i >= 0; --i) {
        WaitingOp& w = waiting_[i];
        if (w.hubKey() != from) continue;
        w.hostFp = newFp;
        if (w.state != WaitingOp::State::Sending && w.state != WaitingOp::State::Queued) continue;
        if (w.shown()) {
            w.state = WaitingOp::State::Refused;
            w.error = QStringLiteral("MOVED");
            continue;
        }
        const QString mark = to + QLatin1Char('|') + w.postId + QLatin1Char('|') + w.emoji;
        if (w.op == QLatin1String("react")) myReactions_.remove(mark);
        else if (w.op == QLatin1String("unreact") && myReactions_.size() < 10000) myReactions_.insert(mark);
        waiting_.removeAt(i);
    }

    // The open channel under its new key, asked again: its posts now name the old host and verify through the chain.
    if (openHub_ == from) {
        openHub_ = to;
        closeThread();
        dropLists(true);
        clearSearch();
        posts_.clear();
        checks_.clear();
        more_ = false;
        historyFailed_ = false;
        historyPending_ = false;
        fetchNewest();
        fetchMembers(to);
        if (pins_.shown) fetchPins();
        if (threads_.shown) fetchThreads();
        emit postsChanged();
    }
    saveSoon();
    emit hubsChanged();
    emit waitingChanged();
    emit unreadChanged();
    emit membersChanged(to);
}

// --- The hub file --------------------------------------------------------------------------------------------

void HubController::loadStore() {
    const QString account = identity_.accountId ? identity_.accountId() : QString();
    const QByteArray key = identity_.masterKey ? identity_.masterKey() : QByteArray();
    if (account.isEmpty() || key.isEmpty() || account == storeAccount_) return;
    storeAccount_ = account;
    const hub::HubStore::Contents c = hub::HubStore::load(account, key);
    reads_.clear();
    readOrder_.clear();
    for (auto it = c.reads.constBegin(); it != c.reads.constEnd(); ++it) setRead(it.key(), it.value());
    waiting_ = c.waiting;
    unsend_ = c.unsend;
    expireOld();
    if (!waiting_.isEmpty()) expiryTimer_->start();
    emit waitingChanged();
}

void HubController::saveSoon() {
    if (!storeAccount_.isEmpty()) saveTimer_->start();
}

void HubController::save() {
    const QString account = identity_.accountId ? identity_.accountId() : QString();
    if (account.isEmpty() || account != storeAccount_ || !identity_.masterKey) return;
    hub::HubStore::save(account, identity_.masterKey(), { reads_, waiting_, unsend_ });
}

}
