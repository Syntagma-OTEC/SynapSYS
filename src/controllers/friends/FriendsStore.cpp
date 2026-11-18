/**
 * @file FriendsStore.cpp
 * @brief Implementation of FriendsStore.h.
 * @author SashexSRB
 */

#include "FriendsStore.h"

#include "src/shared/UsernamePolicy.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QSet>

#include <algorithm>

namespace synapsys::controller::friends {

namespace {
    /** @brief Times beyond 2^53 do not survive JSON; none is that late. */
    constexpr double kMaxTime = 9007199254740992.0;

    std::optional<qint64> timeIn(const QJsonValue& v) {
        if (!v.isDouble()) return std::nullopt;
        const double d = v.toDouble();
        if (!(d >= 0) || d > kMaxTime || d != static_cast<double>(static_cast<qint64>(d))) return std::nullopt;
        return static_cast<qint64>(d);
    }

    QByteArray canonical(const Entry& e) {
        return QJsonDocument(e.toJson()).toJson(QJsonDocument::Compact);
    }

    /** @brief Oldest first by t, then key: the order the limits drop in, the same on every device. */
    bool olderFirst(const Entry& a, const Entry& b) {
        if (a.t != b.t) return a.t < b.t;
        return a.key() < b.key();
    }

    bool isDecimalId(const QString& id) {
        if (id.isEmpty() || id.size() > 20) return false;
        for (const QChar c : id)
            if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
        return id.toULongLong() != 0;
    }
}

// --- Entry --------------------------------------------------------------------------------------------------

QJsonObject Entry::toJson() const {
    QJsonObject o{ { "f", fp }, { "u", userId }, { "s", static_cast<int>(state) }, { "t", static_cast<double>(t) } };
    if (!username.isEmpty()) o.insert("n", username);
    if (!alias.isEmpty()) o.insert("a", alias);
    if (!nickname.isEmpty()) o.insert("k", nickname);
    if (since != 0) o.insert("c", static_cast<double>(since));
    if (verified) o.insert("vf", true);
    if (shareMyStatus) o.insert("sh", true);
    if (requestOnly) o.insert("rq", true);
    return o;
}

std::optional<Entry> Entry::fromJson(const QJsonObject& o) {
    Entry e;
    e.fp = o.value("f").toString();
    e.userId = o.value("u").toString();
    if (!isFp(e.fp) || !isPersonId(e.userId)) return std::nullopt;

    const int s = o.value("s").toInt(-1);
    if (s < 0 || s > 3 || !o.value("s").isDouble()) return std::nullopt;
    e.state = static_cast<State>(s);

    const auto t = timeIn(o.value("t"));
    const auto since = o.contains("c") ? timeIn(o.value("c")) : std::optional<qint64>(0);
    if (!t || !since) return std::nullopt;
    e.t = *t;
    e.since = *since;

    // Names as a server or a person gave them: cleaned and capped; a username that is not one is left out.
    const QString name = o.value("n").toString();
    if (!name.isEmpty() && utils::isValidUsername(name)) e.username = name;
    const QString alias = o.value("a").toString();
    if (alias.size() <= 32 && !alias.isEmpty()) {
        bool ok = alias.at(0) >= QLatin1Char('a') && alias.at(0) <= QLatin1Char('z');
        for (const QChar c : alias)
            ok = ok && ((c >= QLatin1Char('a') && c <= QLatin1Char('z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
                        || c == QLatin1Char('-'));
        if (ok) e.alias = alias;
    }
    e.nickname = cleaned(o.value("k").toString().left(4 * kMaxNickname), kMaxNickname);
    e.verified = o.value("vf").toBool(false);
    e.shareMyStatus = !e.fp.isEmpty() && o.value("sh").toBool(false);

    // Only a friend has a nickname, a verified mark or status sharing; only a removed entry a kind.
    if (e.state != State::Friend) {
        e.nickname.clear();
        e.verified = false;
        e.shareMyStatus = false;
    }
    e.requestOnly = e.state == State::Removed && o.value("rq").toBool(false);
    return e;
}

bool Entry::operator==(const Entry& o) const {
    return fp == o.fp && userId == o.userId && username == o.username && alias == o.alias && state == o.state
        && nickname == o.nickname && since == o.since && verified == o.verified && shareMyStatus == o.shareMyStatus
        && requestOnly == o.requestOnly && t == o.t;
}

// --- Helpers ------------------------------------------------------------------------------------------------

bool isFp(const QString& fp) {
    if (fp.isEmpty()) return true;
    if (fp.size() != 64) return false;
    for (const QChar c : fp)
        if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f')))) return false;
    return true;
}

bool isPersonId(const QString& userId) {
    if (userId.startsWith(QLatin1Char('@'))) return utils::isValidUsername(userId.mid(1));
    return isDecimalId(userId);
}

QString cleaned(const QString& text, int max) {
    QString out;
    out.reserve(qMin(text.size(), max));
    for (const QChar c : text)
        if (!(c.category() == QChar::Other_Control || c.category() == QChar::Other_Format)) out.append(c);
    out = out.simplified().left(max);

    // Not ending on half of a surrogate pair the cut left behind.
    if (!out.isEmpty() && out.back().isHighSurrogate()) out.chop(1);
    return out;
}

bool wins(const Entry& a, const Entry& b) {
    if (a.t != b.t) return a.t > b.t;
    return canonical(a) > canonical(b);
}

// --- FriendsStore -------------------------------------------------------------------------------------------

std::optional<Entry> FriendsStore::get(const QString& key) const {
    const auto it = entries_.constFind(key);
    if (it == entries_.constEnd()) return std::nullopt;
    return *it;
}

bool FriendsStore::isFriend(const QString& key) const {
    const auto it = entries_.constFind(key);
    return it != entries_.constEnd() && it->state == State::Friend;
}

int FriendsStore::count(State state) const {
    return static_cast<int>(std::count_if(entries_.cbegin(), entries_.cend(), [state](const Entry& e) { return e.state == state; }));
}

int FriendsStore::sharing() const {
    return static_cast<int>(std::count_if(entries_.cbegin(), entries_.cend(),
                                          [](const Entry& e) { return e.state == State::Friend && e.shareMyStatus; }));
}

FriendsStore::Result FriendsStore::addOutgoing(const QString& fp, const QString& userId, const QString& username,
                                               const QString& alias, qint64 nowMs) {
    if (!isFp(fp) || !isPersonId(userId)) return Result::Invalid;
    const QString key = fp + QLatin1Char('/') + userId;
    const auto held = get(key);
    if (held && (held->state == State::Friend || held->state == State::Outgoing)) return Result::Unchanged;
    if (count(State::Outgoing) >= kMaxOutgoing) return Result::TooManyOutgoing;

    Entry e;
    e.fp = fp;
    e.userId = userId;
    e.username = username;
    e.alias = alias;
    e.state = State::Outgoing;
    e.since = nowMs;
    e.t = std::max(nowMs, held ? held->t + 1 : nowMs);
    put(e);
    return Result::Ok;
}

FriendsStore::Result FriendsStore::addIncoming(const QString& fp, const QString& userId, const QString& username,
                                               const QString& alias, qint64 atMs, qint64 nowMs) {
    if (!isFp(fp) || !isPersonId(userId)) return Result::Invalid;
    const QString key = fp + QLatin1Char('/') + userId;
    const auto held = get(key);
    if (held && (held->state == State::Friend || held->state == State::Incoming)) return Result::Unchanged;

    // A request out to them already: the two cross, and they are friends (the caller answers it).
    if (held && held->state == State::Outgoing) return makeFriend(fp, userId, username, alias, atMs, nowMs);

    Entry e;
    e.fp = fp;
    e.userId = userId;
    e.username = username;
    e.alias = alias;
    e.state = State::Incoming;
    e.since = atMs;
    e.t = std::max(nowMs, held ? held->t + 1 : nowMs);
    put(e);

    // Past the cap, the oldest request held goes (as removed, so an older copy does not bring it back).
    while (count(State::Incoming) > kMaxIncoming) {
        QList<Entry> in;
        for (const Entry& x : std::as_const(entries_))
            if (x.state == State::Incoming) in.append(x);
        const Entry oldest = *std::min_element(in.cbegin(), in.cend(), [](const Entry& a, const Entry& b) {
            if (a.since != b.since) return a.since < b.since;
            return a.key() < b.key();
        });
        Entry gone = oldest;
        gone.state = State::Removed;
        gone.requestOnly = true;
        gone.t = std::max(nowMs, oldest.t + 1);
        put(gone);
    }
    pruneRemoved();
    return Result::Ok;
}

FriendsStore::Result FriendsStore::makeFriend(const QString& fp, const QString& userId, const QString& username,
                                              const QString& alias, qint64 sinceMs, qint64 nowMs) {
    if (!isFp(fp) || !isPersonId(userId) || userId.startsWith(QLatin1Char('@'))) return Result::Invalid;
    const QString key = fp + QLatin1Char('/') + userId;
    const auto held = get(key);
    if (held && held->state == State::Friend) return Result::Unchanged;
    if (count(State::Friend) >= kMaxFriends) return Result::TooManyFriends;

    Entry e;
    e.fp = fp;
    e.userId = userId;
    e.username = username.isEmpty() && held ? held->username : username;
    e.alias = alias.isEmpty() && held ? held->alias : alias;
    e.state = State::Friend;
    e.since = sinceMs > 0 ? sinceMs : nowMs;
    e.t = std::max(nowMs, held ? held->t + 1 : nowMs);
    put(e);
    return Result::Ok;
}

FriendsStore::Result FriendsStore::remove(const QString& key, qint64 nowMs) {
    const auto it = entries_.find(key);
    if (it == entries_.end()) return Result::NotFound;
    if (it->state == State::Removed) return Result::Unchanged;

    // A friendship ended is a removal; a request that ended (ignored, withdrawn, canceled) is one of its own kind.
    Entry gone = *it;
    gone.requestOnly = it->state != State::Friend;
    gone.state = State::Removed;
    gone.nickname.clear();
    gone.verified = false;
    gone.shareMyStatus = false;
    gone.t = std::max(nowMs, it->t + 1);
    *it = gone;
    pruneRemoved();
    return Result::Ok;
}

FriendsStore::Result FriendsStore::setNickname(const QString& key, const QString& nickname, qint64 nowMs) {
    const auto it = entries_.find(key);
    if (it == entries_.end() || it->state != State::Friend) return Result::NotFound;
    const QString kept = cleaned(nickname, kMaxNickname);
    if (kept == it->nickname) return Result::Unchanged;
    it->nickname = kept;
    it->t = std::max(nowMs, it->t + 1);
    return Result::Ok;
}

FriendsStore::Result FriendsStore::setShareMyStatus(const QString& key, bool share, qint64 nowMs) {
    const auto it = entries_.find(key);
    if (it == entries_.end() || it->state != State::Friend) return Result::NotFound;
    if (it->fp.isEmpty()) return Result::Invalid;   // this server shares presence already
    if (it->shareMyStatus == share) return Result::Unchanged;
    if (share && sharing() >= kMaxSharing) return Result::TooManySharing;
    it->shareMyStatus = share;
    it->t = std::max(nowMs, it->t + 1);
    return Result::Ok;
}

FriendsStore::Result FriendsStore::setVerified(const QString& key, bool verified, qint64 nowMs) {
    const auto it = entries_.find(key);
    if (it == entries_.end() || it->state != State::Friend) return Result::NotFound;
    if (it->verified == verified) return Result::Unchanged;
    it->verified = verified;
    it->t = std::max(nowMs, it->t + 1);
    return Result::Ok;
}

void FriendsStore::noteName(const QString& key, const QString& username, const QString& alias) {
    const auto it = entries_.find(key);
    if (it == entries_.end()) return;
    if (!username.isEmpty() && utils::isValidUsername(username)) it->username = username;
    if (!alias.isEmpty()) it->alias = alias;
}

FriendsStore::Result FriendsStore::setOnlyFriends(bool on, qint64 nowMs) {
    if (onlyFriends_ == on && onlyFriendsT_ != 0) return Result::Unchanged;
    onlyFriends_ = on;
    onlyFriendsT_ = std::max(nowMs, onlyFriendsT_ + 1);
    return Result::Ok;
}

QJsonObject FriendsStore::toJson() const {
    QList<Entry> sorted = entries_.values();
    std::sort(sorted.begin(), sorted.end(), [](const Entry& a, const Entry& b) { return a.key() < b.key(); });

    QJsonArray list;
    for (const Entry& e : sorted) list.append(e.toJson());
    QJsonObject out{ { "v", 1 }, { "e", list } };
    if (onlyFriendsT_ != 0) out.insert("of", QJsonObject{ { "on", onlyFriends_ }, { "t", static_cast<double>(onlyFriendsT_) } });
    if (rt_ != 0) out.insert("rt", static_cast<double>(rt_));
    return out;
}

bool FriendsStore::load(const QJsonObject& record) {
    clear();
    if (record.value("v").toInt() != 1 || !record.value("e").isArray()) return false;
    merge(record);
    return true;
}

bool FriendsStore::merge(const QJsonObject& record) {
    if (record.value("v").toInt() != 1) return false;
    const QJsonValue list = record.value("e");
    if (!list.isArray()) return false;

    const QJsonObject before = toJson();
    const qint64 theirRt = record.contains("rt") ? timeIn(record.value("rt")).value_or(0) : 0;

    // Never more entries read than the caps together allow. One this side lacks, at or before its watermark, was pruned
    // here (or never seen): not taken back.
    constexpr int kMaxEntries = kMaxFriends + kMaxOutgoing + kMaxIncoming + kMaxRemoved + kMaxRemovedRequests;
    int read = 0;
    bool whole = true;
    QSet<QString> theirs;
    for (const QJsonValue& v : list.toArray()) {
        if (++read > kMaxEntries) {
            whole = false;
            break;
        }
        const std::optional<Entry> e = Entry::fromJson(v.toObject());
        if (!e) continue;
        theirs.insert(e->key());
        const auto held = entries_.constFind(e->key());
        if (held == entries_.constEnd() ? e->t > rt_ : wins(*e, *held)) put(*e);
    }

    // What this side holds and the other lacks, at or before the other's watermark: pruned there, so gone here too. Only
    // against a record read whole.
    if (whole && theirRt > 0) {
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->t <= theirRt && !theirs.contains(it.key())) it = entries_.erase(it);
            else ++it;
        }
    }
    rt_ = std::max(rt_, theirRt);

    // "Only friends": the later setting wins.
    const QJsonObject of = record.value("of").toObject();
    if (const auto t = timeIn(of.value("t")); t && *t != 0) {
        const bool on = of.value("on").toBool(false);
        if (*t > onlyFriendsT_ || (*t == onlyFriendsT_ && on && !onlyFriends_)) {
            onlyFriends_ = on;
            onlyFriendsT_ = *t;
        }
    }

    enforceLimits();
    return toJson() != before;
}

void FriendsStore::clear() {
    entries_.clear();
    onlyFriends_ = false;
    onlyFriendsT_ = 0;
    rt_ = 0;
}

void FriendsStore::enforceLimits() {
    // Friends, requests out and sharing flags past their caps: the newest are left out, so what was agreed first stays.
    const auto keepOldest = [this](State state, int cap) {
        QList<Entry> of;
        for (const Entry& e : std::as_const(entries_))
            if (e.state == state) of.append(e);
        if (of.size() <= cap) return;
        std::sort(of.begin(), of.end(), olderFirst);
        for (qsizetype i = cap; i < of.size(); ++i) entries_.remove(of.at(i).key());
    };
    keepOldest(State::Friend, kMaxFriends);
    keepOldest(State::Outgoing, kMaxOutgoing);

    // Requests held past theirs: the oldest go, as on arrival.
    QList<Entry> in;
    for (const Entry& e : std::as_const(entries_))
        if (e.state == State::Incoming) in.append(e);
    if (in.size() > kMaxIncoming) {
        std::sort(in.begin(), in.end(), [](const Entry& a, const Entry& b) {
            if (a.since != b.since) return a.since < b.since;
            return a.key() < b.key();
        });
        for (qsizetype i = 0; i < in.size() - kMaxIncoming; ++i) entries_.remove(in.at(i).key());
    }

    QList<Entry> sharers;
    for (const Entry& e : std::as_const(entries_))
        if (e.state == State::Friend && e.shareMyStatus) sharers.append(e);
    if (sharers.size() > kMaxSharing) {
        std::sort(sharers.begin(), sharers.end(), olderFirst);
        for (qsizetype i = kMaxSharing; i < sharers.size(); ++i) entries_[sharers.at(i).key()].shareMyStatus = false;
    }
    pruneRemoved();
}

void FriendsStore::pruneRemoved() {
    // Each kind within its own budget, the oldest first; the watermark keeps what went gone everywhere.
    for (const bool requests : { false, true }) {
        QList<Entry> removed;
        for (const Entry& e : std::as_const(entries_))
            if (e.state == State::Removed && e.requestOnly == requests) removed.append(e);
        const int cap = requests ? kMaxRemovedRequests : kMaxRemoved;
        if (removed.size() <= cap) continue;
        std::sort(removed.begin(), removed.end(), olderFirst);
        for (qsizetype i = 0; i < removed.size() - cap; ++i) {
            rt_ = std::max(rt_, removed.at(i).t);
            entries_.remove(removed.at(i).key());
        }
    }
}

// --- PresenceBook -------------------------------------------------------------------------------------------

bool PresenceBook::note(const QString& key, const QString& deviceId, const QString& state, qint64 untilMs, qint64 nowMs) {
    if (key.isEmpty() || deviceId.isEmpty() || deviceId.size() > 64) return false;

    Shown s;
    if (state == QLatin1String("online")) s = Shown::Online;
    else if (state == QLatin1String("away")) s = Shown::Away;
    else if (state == QLatin1String("offline")) s = Shown::Offline;
    else return false;

    // Never good for longer than one refresh window from now, whatever the sender's clock says.
    const qint64 until = std::min(untilMs, nowMs + kValidMs);

    if (!people_.contains(key) && people_.size() >= kMaxPeople) {
        // The one heard from longest ago makes room.
        auto oldest = people_.begin();
        for (auto it = people_.begin(); it != people_.end(); ++it)
            if (it->lastMs < oldest->lastMs) oldest = it;
        people_.erase(oldest);
    }
    Person& p = people_[key];
    if (!p.devices.contains(deviceId) && p.devices.size() >= kMaxDevices) {
        auto soonest = p.devices.begin();
        for (auto it = p.devices.begin(); it != p.devices.end(); ++it)
            if (it->untilMs < soonest->untilMs) soonest = it;
        p.devices.erase(soonest);
    }
    p.devices.insert(deviceId, Heard{ s, until });
    p.lastMs = nowMs;
    return true;
}

PresenceBook::Shown PresenceBook::shown(const QString& key, qint64 nowMs) const {
    const auto it = people_.constFind(key);
    if (it == people_.constEnd()) return Shown::Unknown;

    // The most present fresh one: online over away over offline.
    Shown best = Shown::Unknown;
    for (const Heard& h : it->devices) {
        if (h.untilMs <= nowMs) continue;
        if (h.state == Shown::Online) return Shown::Online;
        if (h.state == Shown::Away) best = Shown::Away;
        else if (best == Shown::Unknown) best = Shown::Offline;
    }
    if (best != Shown::Unknown) return best;
    return shares(key, nowMs) ? Shown::Offline : Shown::Unknown;
}

bool PresenceBook::shares(const QString& key, qint64 nowMs) const {
    const auto it = people_.constFind(key);
    return it != people_.constEnd() && nowMs - it->lastMs < kSharesForMs;
}

qint64 PresenceBook::nextChange(qint64 nowMs) const {
    qint64 next = 0;
    for (const Person& p : people_) {
        for (const Heard& h : p.devices)
            if (h.untilMs > nowMs && (next == 0 || h.untilMs < next)) next = h.untilMs;
        const qint64 forgotten = p.lastMs + kSharesForMs;
        if (forgotten > nowMs && (next == 0 || forgotten < next)) next = forgotten;
    }
    return next;
}

// --- PresencePacer -----------------------------------------------------------------------------------------

void PresencePacer::queue(const QString& peer, const QString& state) {
    if (peer.isEmpty()) return;
    if (!states_.contains(peer)) order_.append(peer);
    states_.insert(peer, state);
}

void PresencePacer::drop(const QString& peer) {
    if (states_.remove(peer) > 0) order_.removeAll(peer);
}

std::optional<QString> PresencePacer::queued(const QString& peer) const {
    const auto it = states_.constFind(peer);
    if (it == states_.constEnd()) return std::nullopt;
    return *it;
}

void PresencePacer::trim(qint64 nowMs) const {
    while (!sent_.isEmpty() && nowMs - sent_.first() >= kWindowMs) sent_.removeFirst();
}

int PresencePacer::room(qint64 nowMs, int otherSends) const {
    trim(nowMs);
    return std::max(0, kPerWindow - std::max(0, otherSends) - static_cast<int>(sent_.size()));
}

std::optional<PresencePacer::Send> PresencePacer::take(qint64 nowMs, int otherSends) {
    if (order_.isEmpty() || nextDue(nowMs, otherSends) > nowMs) return std::nullopt;
    Send out;
    out.peer = order_.takeFirst();
    out.state = states_.take(out.peer);
    noteSent(nowMs);
    return out;
}

void PresencePacer::noteSent(qint64 nowMs) {
    trim(nowMs);
    sent_.append(nowMs);
}

qint64 PresencePacer::nextDue(qint64 nowMs, int otherSends) const {
    if (order_.isEmpty()) return 0;
    trim(nowMs);

    // One at least kGapMs after the last; within the window's room, else when the oldest leaves it (or, while this
    // device's other sends fill the window, a gap later to look again).
    qint64 due = sent_.isEmpty() ? nowMs : std::max(nowMs, sent_.last() + kGapMs);
    if (room(nowMs, otherSends) == 0) {
        due = std::max(due, sent_.isEmpty() ? nowMs + kGapMs : std::min(sent_.first() + kWindowMs, nowMs + kGapMs));
        due = std::max(due, nowMs + 1);
    }
    return due;
}

void PresencePacer::clear() {
    order_.clear();
    states_.clear();
}

// --- OwnDevices ---------------------------------------------------------------------------------------------

int OwnDevices::rankOf(const QString& state) {
    if (state == QLatin1String("online")) return 2;
    if (state == QLatin1String("away")) return 1;
    if (state == QLatin1String("offline")) return 0;
    return -1;
}

void OwnDevices::note(const QString& deviceId, const QString& state, qint64 untilMs, qint64 nowMs) {
    const int rank = rankOf(state);
    if (deviceId.isEmpty() || deviceId.size() > 64 || rank < 0) return;

    // As many as an account has devices, give or take; the one running out soonest makes room.
    if (!devices_.contains(deviceId) && devices_.size() >= PresenceBook::kMaxDevices) {
        auto soonest = devices_.begin();
        for (auto it = devices_.begin(); it != devices_.end(); ++it)
            if (it->untilMs < soonest->untilMs) soonest = it;
        devices_.erase(soonest);
    }
    devices_.insert(deviceId, Heard{ rank, std::min(untilMs, nowMs + PresenceBook::kValidMs) });
}

bool OwnDevices::refresher(const QString& self, const QString& state, qint64 nowMs) const {
    const int mine = rankOf(state);
    for (auto it = devices_.constBegin(); it != devices_.constEnd(); ++it) {
        if (it.key() == self || it->untilMs <= nowMs) continue;
        if (it->rank > mine || (it->rank == mine && it.key() < self)) return false;
    }
    return true;
}

bool OwnDevices::covered(const QString& self, const QString& state, qint64 nowMs) const {
    const int mine = rankOf(state);
    for (auto it = devices_.constBegin(); it != devices_.constEnd(); ++it)
        if (it.key() != self && it->untilMs > nowMs && it->rank >= mine) return true;
    return false;
}

qint64 OwnDevices::nextExpiry(qint64 nowMs) const {
    qint64 next = 0;
    for (const Heard& h : devices_)
        if (h.untilMs > nowMs && (next == 0 || h.untilMs < next)) next = h.untilMs;
    return next;
}

}
