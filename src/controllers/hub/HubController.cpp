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
#include "src/network/SecureProtocol.h"
#include "src/utils/AvatarStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QTimer>

#include <sodium.h>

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
    membersPending_.clear();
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
    storeAccount_.clear();
    emit hubsChanged();
    emit waitingChanged();
    emit unreadChanged();
}

void HubController::peersChanged() {
    cardOk_.clear();
    recheck();
    emit postsChanged();
    emit hubsChanged();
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
    bool readsChanged = false;
    for (auto it = reads_.begin(); it != reads_.end();) {
        if (channels.contains(it.key())) {
            ++it;
            continue;
        }
        readOrder_.removeAll(it.key());
        it = reads_.erase(it);
        readsChanged = true;
    }

    // A channel never read here starts read: its old history is not news (D10).
    for (const Hub& h : std::as_const(hubs_))
        for (const Channel& c : h.channels) {
            const QString key = channelKey(h.hostFp, h.hub, c.id);
            if (!reads_.contains(key)) {
                setRead(key, c.last);
                readsChanged = true;
            }
        }
    if (readsChanged) saveSoon();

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
            }
            markRead(openHub_, openChannel_);
        }
    }
    emit hubsChanged();
    emit unreadChanged();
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

// --- The open channel ----------------------------------------------------------------------------------------

bool HubController::open(const QString& key, const QString& channelId) {
    const Hub* h = hub(key);
    if (!h || !h->joined || !channel(key, channelId)) return false;
    if (key == openHub_ && channelId == openChannel_) {
        markRead(key, channelId);
        return true;
    }

    const bool sameHub = key == openHub_;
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
    emit postsChanged();
    emit unreadChanged();
    return true;
}

void HubController::close() {
    if (openHub_.isEmpty()) return;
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
    takeCards(key, obj.value(QLatin1String("cards")).toArray());

    const QJsonArray list = obj.value(QLatin1String("posts")).toArray();
    int taken = 0;
    for (const QJsonValue& v : list) {
        if (++taken > kHistoryPage) break;
        if (auto p = parsePost(v.toObject())) takePost(std::move(*p), false);
    }
    // A page older than the oldest held says whether there is more; the newest page only when nothing older is held.
    if (historyBefore_ != 0 || posts_.size() <= list.size()) more_ = obj.value(QLatin1String("more")).toBool();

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

void HubController::addCard(const QString& key, Card c) {
    c.fp = ownOrFp(c.fp);
    MembersState& state = members_[key];
    QVector<Card>& held = state.cards[c.key()];

    // One per signing key: the newest kept (finding 3); a member has a few at most.
    for (Card& h : held)
        if (h.signPub == c.signPub) {
            if (c.issuedAt > h.issuedAt) h = c;
            return;
        }
    if (held.size() >= 8) {
        auto oldest = std::min_element(held.begin(), held.end(), [](const Card& a, const Card& b) { return a.issuedAt < b.issuedAt; });
        if (oldest->issuedAt >= c.issuedAt) return;
        *oldest = c;
        return;
    }
    if (held.isEmpty() && state.cards.size() > kMembersMax * 2) {
        state.cards.remove(c.key());
        return;
    }
    held.append(c);
}

ServerKey HubController::authorKey(const QString& key, const QString& fp) const {
    const auto linked = [](const QString& serverFp) {
        const auto s = network::PlexusPeersStore::instance().byFingerprint(serverFp);
        return s && s->linked ? s->key : QByteArray();
    };
    return keyForServer(fp, ownFingerprint(), identity_.serverKey ? identity_.serverKey() : QByteArray(), linked,
                        members(key).servers);
}

bool HubController::cardOk(const QString& key, const Card& c) const {
    const QString cacheKey = key + QLatin1Char('|') + c.key() + QLatin1Char('|') + QString::fromLatin1(c.signPub.toHex())
                           + QLatin1Char('|') + QString::number(c.issuedAt);
    if (const auto it = cardOk_.constFind(cacheKey); it != cardOk_.constEnd()) return *it;
    const Hub* h = hub(key);
    bool okay = h && cardVerifies(authorKey(key, c.fp), hostKey(*h), h->hub, c);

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
        if (waiting_[i].op == QLatin1String("post") && waiting_[i].postId == postId && waiting_[i].hubKey() == key) {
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
        return had;
    }
    // The host's reaction counts go with any version (D6).
    merged->first.reactions = post.reactions;
    posts_.insert(post.seq, merged->first);
    checks_.insert(post.seq, merged->second);
    return true;
}

void HubController::onEvent(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    const QString channelId = obj.value(QLatin1String("channel")).toString();
    auto post = parsePost(obj.value(QLatin1String("post")).toObject());
    if (!post || !isHexId(channelId) || !hub(key)) return;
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

    // The channel's newest seq moves on, open or not: what is not open becomes unread (D10); said only when a count changed.
    const int unreadBefore = unread(key, channelId);
    for (Hub& h : hubs_)
        if (h.key() == key)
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
    if (!h || !connected_ || membersPending_.contains(key)) return;
    MembersState& m = members_[key];
    m.order.clear();
    m.complete = false;
    m.failed = false;
    membersPending_.insert(key, 0);
    send(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "offset", 0 }, { "limit", kMembersPage } });
}

void HubController::onMembers(const QJsonObject& obj) {
    const QString key = hubKey(obj.value(QLatin1String("hostFp")).toString(), obj.value(QLatin1String("hub")).toString());
    const auto pending = membersPending_.constFind(key);
    if (pending == membersPending_.constEnd()) return;
    const int offset = *pending;
    membersPending_.remove(key);
    const Hub* h = hub(key);
    if (!h) return;
    if (!ok(obj)) {
        members_[key].failed = true;
        emit membersChanged(key);
        return;
    }

    Members page = parseMembers(obj);
    {
        MembersState& state = members_[key];
        state.total = page.total;
        if (offset == 0) {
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
    if (got > 0 && next < std::min(state.total, kMembersMax) && state.order.size() < kMembersMax) {
        membersPending_.insert(key, next);
        send(MAGIC_HUB_MEMBERS, QJsonObject{ { "hostFp", h->hostFp }, { "hub", h->hub }, { "offset", next }, { "limit", kMembersPage } });
    } else {
        state.complete = true;
    }

    if (key == openHub_) {
        recheck();
        emit postsChanged();
    }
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
    return members(key).admins.contains(memberKey(ownOrFp(fp), userId));
}

bool HubController::mayPost(const QString& key, const QString& channelId) const {
    const Hub* h = hub(key);
    const Channel* c = channel(key, channelId);
    if (!h || !c || !h->joined) return false;
    if (!c->announcement) return true;
    return identity_.userId && isAdmin(key, QString(), identity_.userId());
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
    QStringList taken{ identity_.homeName ? identity_.homeName() : QString() };
    for (const auto& linked : network::PlexusPeersStore::instance().linked()) taken << linked.alias;
    const ServerEntry* s = server(key, wanted);
    return vouchedName(s ? s->alias : QString(), wanted, taken);
}

QByteArray HubController::serverKeyOf(const QString& key, const QString& fp) const {
    // The key D5 would check a card with: own, linked, or vouched for by the host and matching the fingerprint.
    return authorKey(key, ownOrFp(fp)).key;
}

QString HubController::serverIconOf(const QString& key, const QString& fp) const {
    // Icons only of servers this one links with: a server known only by the host's word gets its letter (finding 5).
    Q_UNUSED(key);
    const QString wanted = ownOrFp(fp);
    if (wanted.isEmpty()) return {};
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
    const Hub* h = hub(openHub_);
    if (!h) return {};
    QVector<Card> cards;
    const auto it = members_.constFind(openHub_);
    if (it != members_.constEnd())
        for (const Card& c : it->cards.value(memberKey(post.authorFp, post.authorId)))
            if (cardOk(openHub_, c)) cards.append(c);
    if (cards.isEmpty()) {
        // None that verifies: none held at all, or the held ones fail.
        Verdict v;
        const bool anyHeld = it != members_.constEnd() && !it->cards.value(memberKey(post.authorFp, post.authorId)).isEmpty();
        v.check = !anyHeld ? Check::NoCard : authorKey(openHub_, post.authorFp).source == KeySource::Unknown ? Check::NoKey : Check::BadCard;
        return v;
    }
    return hubwire::verifyPost(post, hostKey(*h), h->hub, openChannel_, cards, authorKey(openHub_, post.authorFp));
}

void HubController::recheck() {
    // Held posts are the verified versions, or the failed ones as they came: checked again with the cards held now.
    for (auto it = posts_.begin(); it != posts_.end(); ++it) {
        const Verdict v = verifyPost(it.value());
        if (v.check == Check::Valid && it->edited && !v.editValid) {
            it->edited = false;
            it->editText.clear();
            it->editSig.clear();
            it->editTime = 0;
        }
        checks_.insert(it.key(), v.check);
    }
}

// --- Acts ----------------------------------------------------------------------------------------------------

bool HubController::sign(WaitingOp& op) const {
    const Hub* h = hub(op.hubKey());
    if (!h || !identity_.signPrivateKey || !identity_.serverKey || !identity_.userId) return false;
    const Act a{ hostKey(*h), op.hub, op.channel, identity_.serverKey(), identity_.userId(), op.op, op.postId, op.timeMs,
                 payloadOf(op.op, op.text, op.emoji) };
    op.sig = signAct(identity_.signPrivateKey(), a);
    return op.sig.size() == 64;
}

HubController::ActError HubController::act(const QString& op, const QString& postId, const QString& text, const QString& emoji) {
    const Hub* h = hub(openHub_);
    if (!h || !h->joined || !channel(openHub_, openChannel_)) return ActError::NotFound;

    // Posts and the other acts are capped apart, so hidden acts never keep a post from going (finding 4d).
    const bool isPost = op == QLatin1String("post");
    const int same = int(std::count_if(waiting_.begin(), waiting_.end(), [&](const WaitingOp& w) {
        return (w.op == QLatin1String("post")) == isPost;
    }));
    if (same >= kWaitingMax) return ActError::Full;

    WaitingOp w;
    w.hostFp = h->hostFp;
    w.hub = h->hub;
    w.channel = openChannel_;
    w.opId = newId();
    w.op = op;
    w.postId = postId;
    w.timeMs = now();
    w.text = text;
    w.emoji = emoji;
    w.queuedMs = w.timeMs;
    if (hostKey(*h).isEmpty() || !sign(w)) return ActError::NoKey;

    if ((op == QLatin1String("react") || op == QLatin1String("unreact")) && myReactions_.size() < 10000) {
        const QString mark = openHub_ + QLatin1Char('|') + postId + QLatin1Char('|') + emoji;
        if (op == QLatin1String("react")) myReactions_.insert(mark);
        else myReactions_.remove(mark);
    }
    waiting_.append(w);
    saveSoon();
    if (connected_) send(MAGIC_HUB_OP, opBody(w));
    if (!expiryTimer_->isActive()) expiryTimer_->start();
    emit waitingChanged();
    return ActError::None;
}

HubController::ActError HubController::post(const QString& typed) {
    const QString text = typed.trimmed();
    if (text.isEmpty()) return ActError::Empty;
    if (!textFits(text)) return ActError::TooLong;
    if (!mayPost(openHub_, openChannel_)) return ActError::NotAllowed;
    return act(QStringLiteral("post"), newId(), text, QString());
}

HubController::ActError HubController::edit(const QString& postId, const QString& typed) {
    const QString text = typed.trimmed();
    if (text.isEmpty()) return ActError::Empty;
    if (!textFits(text)) return ActError::TooLong;
    bool mine = false;
    for (const Post& p : posts_)
        if (p.postId == postId && !p.deleted) mine = p.authorFp.isEmpty() && identity_.userId && p.authorId == identity_.userId();
    if (!mine) return ActError::NotAllowed;
    return act(QStringLiteral("edit"), postId, text, QString());
}

HubController::ActError HubController::remove(const QString& postId) {
    bool mine = false;
    for (const Post& p : posts_)
        if (p.postId == postId && !p.deleted) mine = p.authorFp.isEmpty() && identity_.userId && p.authorId == identity_.userId();
    if (!mine) return ActError::NotAllowed;
    return act(QStringLiteral("delete"), postId, QString(), QString());
}

HubController::ActError HubController::react(const QString& postId, const QString& emoji, bool on) {
    if (!isEmoji(emoji)) return ActError::NotAllowed;
    bool found = false;
    int kinds = 0;
    bool had = false;
    for (const Post& p : posts_)
        if (p.postId == postId && !p.deleted) {
            found = true;
            kinds = p.reactions.size();
            for (const Reaction& r : p.reactions) had = had || r.emoji == emoji;
        }
    if (!found) return ActError::NotFound;
    if (on && !had && kinds >= kDistinctEmojiMax) return ActError::Full;
    return act(on ? QStringLiteral("react") : QStringLiteral("unreact"), postId, QString(), emoji);
}

/** @brief A waiting act the host refused or that expired: what it means here. */
void HubController::refuseOrExpire(int index, WaitingOp::State state, const QString& error) {
    WaitingOp& w = waiting_[index];

    // A post sent again after a Retry, refused as its postId is taken: the first one was stored (finding 4b).
    if (w.op == QLatin1String("post") && w.retried && error == QLatin1String("NOT_ALLOWED")) {
        const QString key = w.hubKey();
        waiting_.removeAt(index);
        if (key == openHub_) fetchNewest();
        return;
    }

    // Edits, deletes and reactions are not shown while they wait: they go, and say why (finding 4c); a reaction's
    // mark here is taken back (finding 12).
    if (w.op != QLatin1String("post")) {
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
        if (status == QLatin1String("stored")) waiting_.removeAt(i);   // its event brings the post
        else if (status == QLatin1String("queued")) waiting_[i].state = WaitingOp::State::Queued;
        else refuseOrExpire(i, WaitingOp::State::Refused, errorWord(obj.value(QLatin1String("error"))));
        saveSoon();
        emit waitingChanged();
        return;
    }
}

void HubController::onOpState(const QJsonObject& obj) {
    const QString opId = obj.value(QLatin1String("opId")).toString();
    const QString state = obj.value(QLatin1String("state")).toString();
    for (int i = 0; i < waiting_.size(); ++i) {
        if (waiting_[i].opId != opId) continue;
        if (state == QLatin1String("stored")) waiting_.removeAt(i);
        else if (state == QLatin1String("refused")) refuseOrExpire(i, WaitingOp::State::Refused, errorWord(obj.value(QLatin1String("error"))));
        else if (state == QLatin1String("expired")) refuseOrExpire(i, WaitingOp::State::Expired, QString());
        else return;
        saveSoon();
        emit waitingChanged();
        return;
    }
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
