#include "SyncItems.h"

#include <QJsonDocument>
#include <QtEndian>

#include <algorithm>

namespace synapsys::network {

namespace {
    using Kind = SyncCrypto::Kind;

    QString b64(const QByteArray& bytes) { return QString::fromLatin1(bytes.toBase64()); }

    std::optional<QByteArray> unb64(const QJsonValue& value, int exactBytes = -1) {
        if (!value.isString()) return std::nullopt;
        auto bytes = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!bytes) return std::nullopt;
        if (exactBytes >= 0 && (*bytes).size() != exactBytes) return std::nullopt;
        return *bytes;
    }

    /** @brief Roughly what a draft costs to hold and to send. */
    qint64 draftCost(const SyncEntry::Draft& draft) {
        return 200 + draft.key.size() + QJsonDocument(QJsonArray{ draft.value }).toJson(QJsonDocument::Compact).size();
    }

    bool isMessageKind(Kind kind) { return kind == Kind::Message; }
}

// --- SyncLink --------------------------------------------------------------------

QByteArray SyncLink::valueHash(const QJsonValue& value) {
    const QJsonValue v = value.isUndefined() ? QJsonValue(QJsonValue::Null) : value;
    return SyncCrypto::hash(QJsonDocument(QJsonArray{ v }).toJson(QJsonDocument::Compact));
}

SyncEntry SyncLink::stubOf(const SyncEntry& entry) {
    SyncEntry stub = entry;
    stub.value = QJsonObject{ { "vh", b64(valueHash(entry.value)) } };
    return stub;
}

QByteArray SyncLink::linkHash(const SyncEntry& entry, SyncCrypto::Kind kind) {
    return SyncEntry::hash(kind == Kind::Tombstone ? entry.serialize() : stubOf(entry).serialize());
}

bool SyncLink::isStub(const SyncEntry& entry) {
    if (!entry.value.isObject()) return false;
    const QJsonObject obj = entry.value.toObject();
    return obj.size() == 1 && unb64(obj.value("vh"), SyncCrypto::kTagBytes).has_value();
}

QString SyncLink::stubTagKey(const QString& device, quint64 counter) {
    return QStringLiteral("stub:%1:%2").arg(device).arg(counter);
}

QString SyncLink::pageTagKey(const QString& compactionId, int index) {
    return QStringLiteral("snap:%1:%2").arg(compactionId).arg(index);
}

// --- SyncGate --------------------------------------------------------------------

SyncGate::Verdict SyncGate::judge(const QString& device, qint64 seq, quint32 rowSkv, const Hlc* t, qint64 nowMs) const {
    if (!listed.contains(device)) return Verdict::Unknown;

    // Removed: what it wrote before stays; nothing after, and nothing a sibling hands over.
    const auto gone = removedAt.constFind(device);
    if (gone != removedAt.constEnd() && (seq <= 0 || seq > *gone)) return Verdict::Removed;

    if (judgePage(device, seq, rowSkv) != Verdict::Counts) return Verdict::Refused;
    return !t || inTime(*t, nowMs) ? Verdict::Counts : Verdict::Ahead;
}

SyncGate::Verdict SyncGate::judgePage(const QString& device, qint64 seq, quint32 rowSkv) const {
    // Sealed under an SK older than the newest, well after the newest came: only a device still listed,
    // never one the new SK was made to shut out.
    if (seq > 0 && rowSkv > 0 && rowSkv < skv && skvSince > 0 && seq > skvSince + kSkvSlack && !current.contains(device))
        return Verdict::Refused;
    return Verdict::Counts;
}

QStringList SyncGate::takeList(const QStringList& ids, const QString& self, qint64 seq) {
    QSet<QString> now;
    for (const QString& id : ids)
        if (model::ids::isDeviceId(id)) now.insert(id);
    if (now.isEmpty()) return {};

    // Gone from the list since: removed. Every id on it is a writer from now on.
    QStringList gone;
    const QSet<QString> before = current;
    for (const QString& id : before)
        if (!now.contains(id) && id != self && remove(id, seq)) gone << id;
    for (const QString& id : now) {
        if (listed.size() < kMaxIds) listed.insert(id);
        removedAt.remove(id);
    }
    current = now;
    if (model::ids::isDeviceId(self)) {
        current.insert(self);
        listed.insert(self);
    }
    return gone;
}

bool SyncGate::remove(const QString& device, qint64 seq) {
    current.remove(device);
    if (removedAt.contains(device) || removedAt.size() >= kMaxIds) return false;
    removedAt.insert(device, seq);
    return true;
}

void SyncGate::noteRow(quint32 rowSkv, qint64 seq) {
    if (skv > 0 && rowSkv >= skv && seq > 0 && (skvSince == 0 || seq < skvSince)) skvSince = seq;
}

void SyncGate::noteKeys(quint32 version, qint64 seq) {
    if (version <= skv) return;
    skv = version;
    skvSince = seq;
}

QJsonObject SyncGate::toJson() const {
    QJsonObject gone;
    for (auto it = removedAt.constBegin(); it != removedAt.constEnd(); ++it) gone.insert(it.key(), static_cast<double>(*it));
    return QJsonObject{ { "listed", QJsonArray::fromStringList(QStringList(listed.cbegin(), listed.cend())) },
                        { "current", QJsonArray::fromStringList(QStringList(current.cbegin(), current.cend())) },
                        { "removed", gone }, { "skv", static_cast<double>(skv) }, { "skvSince", static_cast<double>(skvSince) } };
}

SyncGate SyncGate::fromJson(const QJsonObject& obj) {
    SyncGate g;
    for (const QJsonValue& v : obj.value("listed").toArray())
        if (model::ids::isDeviceId(v.toString()) && g.listed.size() < kMaxIds) g.listed.insert(v.toString());
    for (const QJsonValue& v : obj.value("current").toArray())
        if (model::ids::isDeviceId(v.toString()) && g.current.size() < kMaxIds) g.current.insert(v.toString());
    const QJsonObject gone = obj.value("removed").toObject();
    for (auto it = gone.begin(); it != gone.end() && g.removedAt.size() < kMaxIds; ++it)
        if (model::ids::isDeviceId(it.key())) g.removedAt.insert(it.key(), static_cast<qint64>(std::max(0.0, it.value().toDouble())));
    g.skv = static_cast<quint32>(std::clamp(obj.value("skv").toDouble(), 0.0, 4294967295.0));
    g.skvSince = static_cast<qint64>(std::max(0.0, obj.value("skvSince").toDouble()));
    return g;
}

QJsonObject SyncGate::seedJson() const {
    // The removed devices first: the ones a newcomer cannot learn from the list it joins.
    QStringList ids;
    QJsonObject gone;
    for (auto it = removedAt.constBegin(); it != removedAt.constEnd() && ids.size() < kMaxSeed; ++it) {
        if (!listed.contains(it.key())) continue;
        ids << it.key();
        gone.insert(it.key(), static_cast<double>(*it));
    }
    QStringList rest(listed.cbegin(), listed.cend());
    std::sort(rest.begin(), rest.end());
    for (const QString& id : std::as_const(rest)) {
        if (ids.size() >= kMaxSeed) break;
        if (!removedAt.contains(id)) ids << id;
    }
    return QJsonObject{ { "listed", QJsonArray::fromStringList(ids) }, { "removed", gone } };
}

std::optional<SyncGate::Seed> SyncGate::parseSeed(const QJsonObject& obj) {
    if (obj.size() != 2 || !obj.value("listed").isArray() || !obj.value("removed").isObject()) return std::nullopt;
    const QJsonArray listed = obj.value("listed").toArray();
    const QJsonObject gone = obj.value("removed").toObject();
    if (listed.size() > kMaxSeed || gone.size() > listed.size()) return std::nullopt;

    Seed seed;
    QSet<QString> seen;
    for (const QJsonValue& v : listed) {
        const QString id = v.toString();
        if (!model::ids::isDeviceId(id) || seen.contains(id)) return std::nullopt;
        seen.insert(id);
        seed.listed << id;
    }

    // A removal is of a listed device, at a seq a log can have.
    for (auto it = gone.begin(); it != gone.end(); ++it) {
        const double seq = it.value().toDouble(-1);
        if (!seen.contains(it.key()) || !it.value().isDouble() || seq < 0 || seq > 9007199254740991.0
            || seq != static_cast<double>(static_cast<qint64>(seq)))
            return std::nullopt;
        seed.removedAt.insert(it.key(), static_cast<qint64>(seq));
    }
    return seed;
}

QStringList SyncGate::takeSeed(const Seed& seed) {
    QStringList open;
    for (const QString& id : seed.listed) {
        if (!model::ids::isDeviceId(id) || current.contains(id)) continue;
        if (!listed.contains(id)) {
            if (listed.size() >= kMaxIds) continue;
            listed.insert(id);
        }

        // Removed there: what it wrote up to then counts, never more than either side knows of it.
        const auto there = seed.removedAt.constFind(id);
        if (there != seed.removedAt.constEnd()) {
            const auto here = removedAt.constFind(id);
            if (here == removedAt.constEnd()) {
                if (removedAt.size() < kMaxIds) removedAt.insert(id, *there);
            } else if (*here < *there) {
                removedAt.insert(id, *there);
            }
        } else if (!removedAt.contains(id)) {
            open << id;
        }
    }
    return open;
}

// --- SyncUnknownHold -------------------------------------------------------------

bool SyncUnknownHold::hold(qint64 seq, const QString& device) {
    if (!active_ || seq <= 0 || !model::ids::isDeviceId(device) || rows_.size() >= kMaxHeld) return false;
    rows_.insert(seq, device);
    devices_.insert(device);
    return true;
}

SyncUnknownHold::Outcome SyncUnknownHold::end(const SyncGate& gate) {
    Outcome out;
    for (auto it = rows_.constBegin(); it != rows_.constEnd(); ++it)
        (gate.listed.contains(it.value()) ? out.taken : out.dropped) << it.key();
    rows_.clear();
    devices_.clear();
    active_ = false;
    return out;
}

// --- SyncFoldLimit ---------------------------------------------------------------

bool SyncFoldLimit::take(qint64 seq, SyncGate::Verdict verdict) {
    if (stoppedAt_ > 0) return false;

    // Never anyone's (a removed writer's late row), content no reader takes (stamped ahead), or a row
    // unreadable here for a week: folded over.
    if (verdict == SyncGate::Verdict::Removed) ++dropped_;
    if (verdict == SyncGate::Verdict::Ahead) ++ahead_;
    if (verdict == SyncGate::Verdict::Stale) ++stale_;

    // The first row that may count elsewhere, or later: the fold ends before it, and it stays in the log.
    if (verdict != SyncGate::Verdict::Counts && verdict != SyncGate::Verdict::Removed && verdict != SyncGate::Verdict::Ahead
        && verdict != SyncGate::Verdict::Stale) {
        stoppedAt_ = std::max<qint64>(1, seq);
        unknown_ = verdict == SyncGate::Verdict::Unknown;
        return false;
    }
    last_ = std::max(last_, seq);
    return true;
}

// --- SyncLedger ------------------------------------------------------------------

std::optional<SyncLedger::Item> SyncLedger::item(const QString& key) const {
    const auto it = items_.constFind(key);
    if (it == items_.constEnd()) return std::nullopt;
    return *it;
}

bool SyncLedger::offer(const QString& key, const Hlc& t, const QJsonValue& value) {
    if (!t.isValid() || key.isEmpty()) return false;

    const auto it = items_.find(key);
    if (it == items_.end()) {
        if (items_.size() >= kMaxItems) return false;
        items_.insert(key, { t, SyncLink::valueHash(value) });
        return true;
    }
    if (!SyncEntry::wins(t, it->t)) return false;
    it->t = t;
    it->vh = SyncLink::valueHash(value);
    return true;
}

void SyncLedger::noteLocal(const QString& key, const Hlc& t, const QJsonValue& value) {
    if (key.isEmpty() || (!items_.contains(key) && items_.size() >= kMaxItems)) return;
    items_.insert(key, { t, SyncLink::valueHash(value) });
}

QList<QPair<QString, QJsonValue>> SyncLedger::changes(const QString& prefix, const QMap<QString, QJsonValue>& current) const {
    QList<QPair<QString, QJsonValue>> out;

    // New or changed values.
    for (auto it = current.constBegin(); it != current.constEnd(); ++it) {
        if (!it.key().startsWith(prefix)) continue;
        const auto held = items_.constFind(it.key());
        if (held == items_.constEnd()) {
            if (items_.size() + out.size() >= kMaxItems) continue;
        } else if (held->vh == SyncLink::valueHash(it.value())) {
            continue;
        }
        out.append({ it.key(), it.value() });
    }

    // Gone since: a deletion, unless the ledger holds one already.
    static const QByteArray nullHash = SyncLink::valueHash(QJsonValue(QJsonValue::Null));
    for (auto it = items_.constBegin(); it != items_.constEnd(); ++it) {
        if (!it.key().startsWith(prefix) || current.contains(it.key()) || it->vh == nullHash) continue;
        out.append({ it.key(), QJsonValue(QJsonValue::Null) });
    }
    return out;
}

quint64 SyncLedger::shortHash(const QString& key) {
    const QByteArray h = SyncCrypto::hash(key.toUtf8());
    return qFromLittleEndian<quint64>(h.constData());
}

bool SyncLedger::seen(const QString& messageKey) const {
    return seen_.contains(shortHash(messageKey));
}

void SyncLedger::markSeen(const QString& messageKey) {
    if (seen_.size() < kMaxSeen) seen_.insert(shortHash(messageKey));
}

void SyncLedger::markRemoved(const QString& messageKey) {
    if (!messageKey.isEmpty() && removed_.size() < kMaxSeen) removed_.insert(shortHash(messageKey));
}

bool SyncLedger::removed(const QString& messageKey) const {
    return !messageKey.isEmpty() && removed_.contains(shortHash(messageKey));
}

void SyncLedger::holdEdit(const QString& editKey, const Hlc& t, const QJsonValue& value) {
    if (SyncKeys::family(editKey) != SyncKeys::Family::Edit || !t.isValid()) return;
    const auto it = held_.constFind(editKey);
    if (it != held_.constEnd() ? !SyncEntry::wins(t, it->first) : held_.size() >= kMaxHeldEdits) return;
    held_.insert(editKey, { t, value });
}

std::optional<QPair<Hlc, QJsonValue>> SyncLedger::heldEdit(const QString& editKey) const {
    const auto it = held_.constFind(editKey);
    if (it == held_.constEnd()) return std::nullopt;
    return *it;
}

QJsonObject SyncLedger::toJson() const {
    QJsonObject items;
    for (auto it = items_.constBegin(); it != items_.constEnd(); ++it)
        items.insert(it.key(), QJsonArray{ static_cast<double>(it->t.ms), static_cast<double>(it->t.n), it->t.d, b64(it->vh) });

    const auto packed = [](const QSet<quint64>& set) {
        QByteArray bytes;
        bytes.reserve(set.size() * 8);
        for (quint64 h : set) {
            char le[8];
            qToLittleEndian(h, le);
            bytes.append(le, 8);
        }
        return b64(bytes);
    };
    QJsonObject edits;
    for (auto it = held_.constBegin(); it != held_.constEnd(); ++it) edits.insert(it.key(), QJsonArray{ it->first.toJson(), it->second });
    return QJsonObject{ { "i", items }, { "s", packed(seen_) }, { "x", packed(removed_) }, { "e", edits } };
}

std::optional<SyncLedger> SyncLedger::fromJson(const QJsonObject& obj) {
    SyncLedger ledger;
    const QJsonObject items = obj.value("i").toObject();
    for (auto it = items.constBegin(); it != items.constEnd() && ledger.items_.size() < kMaxItems; ++it) {
        const QJsonArray a = it.value().toArray();
        if (a.size() != 4 || !SyncKeys::isValid(it.key())) return std::nullopt;
        Hlc t;
        t.ms = static_cast<qint64>(a.at(0).toDouble(-1));
        t.n = static_cast<quint32>(a.at(1).toDouble());
        t.d = a.at(2).toString();
        const auto vh = unb64(a.at(3), SyncCrypto::kTagBytes);
        if (!t.isValid() || !vh) return std::nullopt;
        ledger.items_.insert(it.key(), { t, *vh });
    }

    const auto unpack = [](const QJsonValue& value, QSet<quint64>& set) {
        const auto bytes = unb64(value.isUndefined() ? QJsonValue(QString()) : value);
        if (!bytes || bytes->size() % 8 != 0) return false;
        for (qsizetype i = 0; i + 8 <= bytes->size() && set.size() < kMaxSeen; i += 8)
            set.insert(qFromLittleEndian<quint64>(bytes->constData() + i));
        return true;
    };
    if (!unpack(obj.value("s"), ledger.seen_) || !unpack(obj.value("x"), ledger.removed_)) return std::nullopt;

    const QJsonObject edits = obj.value("e").toObject();
    for (auto it = edits.begin(); it != edits.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (const auto t = Hlc::fromJson(a.at(0))) ledger.holdEdit(it.key(), *t, a.at(1));
    }
    return ledger;
}

// --- SyncWriter ------------------------------------------------------------------

bool SyncWriter::adoptHead(const SyncEntry::Head& head) {
    if (head_.c != 0 || !retained_.isEmpty() || !inflight_.isEmpty() || head.c == 0 || head.hash.size() != SyncEntry::kHashBytes)
        return false;
    head_ = head;
    return true;
}

bool SyncWriter::catchUp(const SyncEntry::Head& logged) {
    if (!inflight_.isEmpty() || logged.c <= head_.c || logged.hash.size() != SyncEntry::kHashBytes) return false;

    // Sealed and not answered: drafts again, before the others, with their own clocks.
    QList<Pending> back;
    for (const Out& out : retained_) {
        if (out.full.isEmpty()) continue;   // a stub of what could not go at all
        const auto whole = SyncEntry::parse(out.full);
        if (!whole) continue;
        const bool message = isMessageKind(out.fullKind);
        const bool once = message && SyncKeys::family(whole->key) != SyncKeys::Family::Edit;
        back.append({ SyncEntry::Draft{ whole->key, whole->value, out.fullKind, once }, whole->hlc, out.pins });
    }
    retained_.clear();
    for (const Pending& p : back) draftBytes_ += draftCost(p.draft);
    drafts_ = back + drafts_;

    head_ = logged;
    return true;
}

bool SyncWriter::enqueue(const SyncEntry::Draft& draft, const Hlc& t, const QStringList& pins) {
    if (!draft.isValid() || !t.isValid()) return false;
    const qint64 cost = draftCost(draft);
    if (draftBytes_ + cost > kMaxDraftBytes) return false;

    drafts_.append({ draft, t, isMessageKind(draft.kind) ? pins : QStringList() });
    draftBytes_ += cost;
    return true;
}

SyncWriter::Out SyncWriter::stubFor(const Out& out) {
    Out stub;
    stub.entry = SyncLink::stubOf(out.entry);
    stub.kind = Kind::Tombstone;
    stub.once = false;
    stub.tagKey = SyncLink::stubTagKey(out.entry.device, out.entry.counter);
    stub.plaintext = stub.entry.serialize();
    stub.full = out.full;
    stub.fullKind = out.fullKind;
    stub.link = SyncLink::linkHash(stub.entry, Kind::Tombstone);
    return stub;
}

QList<SyncWriter::Out> SyncWriter::takeFrame(bool messagesEnabled, int maxEntries, qint64 maxBytes, int maxPins) {
    QList<Out> frame;
    if (!inflight_.isEmpty() || maxEntries <= 0) return frame;

    qint64 bytes = 0;
    int pins = 0;
    const auto fits = [&](const Out& out) {
        if (frame.isEmpty()) return true;
        const qint64 size = SyncCrypto::sealedSize(out.plaintext.size());
        return frame.size() < maxEntries && bytes + size <= maxBytes && pins + out.pins.size() <= maxPins;
    };
    const auto add = [&](const Out& out) {
        bytes += SyncCrypto::sealedSize(out.plaintext.size());
        pins += static_cast<int>(out.pins.size());
        frame.append(out);
    };

    // Sealed before, kept: as they were, first.
    while (!retained_.isEmpty() && fits(retained_.first())) add(retained_.takeFirst());

    // Then the drafts, each numbered and linked as it is sealed.
    while (retained_.isEmpty() && !drafts_.isEmpty()) {
        const Pending& p = drafts_.first();
        SyncEntry entry = SyncEntry::next(head_, deviceId_, p.t, p.draft);
        if (!entry.isValid()) {
            draftBytes_ -= draftCost(p.draft);
            drafts_.removeFirst();
            continue;
        }

        Out out;
        out.entry = entry;
        out.kind = p.draft.kind;
        out.once = p.draft.once;
        out.tagKey = p.draft.key;
        out.pins = p.pins;
        out.plaintext = entry.serialize();
        out.full = out.plaintext;
        out.fullKind = out.kind;
        out.link = SyncLink::linkHash(entry, out.kind);

        // Too large to seal: it cannot go at all; its stub keeps the link.
        const bool tooLarge = SyncCrypto::bucketFor(out.plaintext.size()) == 0;
        if (tooLarge || (!messagesEnabled && isMessageKind(out.kind))) out = stubFor(out);
        if (tooLarge) out.full.clear();

        if (!fits(out)) break;
        head_ = { entry.counter, out.link };
        draftBytes_ -= draftCost(p.draft);
        drafts_.removeFirst();
        add(out);
    }

    inflight_ = frame;
    return frame;
}

SyncWriter::Settled SyncWriter::settle(const QList<Result>& results) {
    Settled settled;
    QList<Out> again;

    for (qsizetype i = 0; i < inflight_.size(); ++i) {
        const Out& out = inflight_.at(i);
        if (i >= results.size()) {
            again.append(out);
            continue;
        }

        const Result& r = results.at(i);
        if (r.seq > 0) {
            settled.stored.append(out);
            continue;
        }

        // What may become its stub: a once entry the log has (EXISTS), a message entry the switch
        // or the server refuses (DISABLED, INVALID_FORMAT), a msg entry past the cap (LOG_FULL).
        // Items, edits and deletions are never given up: they go again later as they were.
        const QString& e = r.error;
        const bool message = isMessageKind(out.kind);
        const bool msgEntry = message && SyncKeys::family(out.entry.key) == SyncKeys::Family::Msg;
        bool stub = false;
        if (e == QLatin1String("LOG_FULL")) {
            settled.logFull = true;
            stub = msgEntry;
        } else if (e == QLatin1String("EXISTS")) {
            stub = out.once;
        } else if (e == QLatin1String("DISABLED")) {
            settled.disabled = settled.disabled || message;
            stub = message;
        } else if (e == QLatin1String("INVALID_FORMAT")) {
            stub = message;
        } else if (e == QLatin1String("NO_COMPACTION")) {
            continue;
        }

        // A stub refused is not sent a third way: the reader sees a hole there.
        if (out.kind == Kind::Tombstone && (e == QLatin1String("EXISTS") || e == QLatin1String("INVALID_FORMAT"))) continue;
        if (stub) {
            again.append(stubFor(out));
            continue;
        }
        again.append(out);
        settled.retry = true;
    }
    inflight_.clear();

    retained_ = again + retained_;
    std::stable_sort(retained_.begin(), retained_.end(),
                     [](const Out& a, const Out& b) { return a.entry.counter < b.entry.counter; });
    return settled;
}

void SyncWriter::requeueInFlight() {
    retained_ = inflight_ + retained_;
    inflight_.clear();
    std::stable_sort(retained_.begin(), retained_.end(),
                     [](const Out& a, const Out& b) { return a.entry.counter < b.entry.counter; });
}

void SyncWriter::restub(const SyncEntry& entry, SyncCrypto::Kind kind, const QByteArray& plaintext) {
    if (!entry.isValid() || entry.device != deviceId_ || entry.counter > head_.c) return;
    for (const Out& out : inflight_ + retained_)
        if (out.entry.counter == entry.counter) return;

    Out out;
    out.entry = entry;
    out.kind = kind;
    out.plaintext = plaintext;
    out.full = plaintext;
    out.fullKind = kind;
    out.link = SyncLink::linkHash(entry, kind);
    retained_.append(stubFor(out));
    std::stable_sort(retained_.begin(), retained_.end(),
                     [](const Out& a, const Out& b) { return a.entry.counter < b.entry.counter; });
}

void SyncWriter::dropMessageDrafts() {
    for (qsizetype i = drafts_.size() - 1; i >= 0; --i) {
        if (!isMessageKind(drafts_.at(i).draft.kind)) continue;
        draftBytes_ -= draftCost(drafts_.at(i).draft);
        drafts_.removeAt(i);
    }
    for (Out& out : retained_)
        if (isMessageKind(out.kind)) out = stubFor(out);
}

QJsonObject SyncWriter::outJson(const Out& out) {
    QJsonObject o{ { "k", static_cast<int>(out.kind) }, { "g", out.tagKey }, { "p", b64(out.plaintext) },
                   { "fk", static_cast<int>(out.fullKind) } };
    if (out.once) o["o"] = true;
    if (!out.pins.isEmpty()) o["pins"] = QJsonArray::fromStringList(out.pins);
    if (out.full != out.plaintext) o["f"] = b64(out.full);
    return o;
}

std::optional<SyncWriter::Out> SyncWriter::outFromJson(const QJsonObject& o) {
    Out out;
    const int kind = o.value("k").toInt();
    const int fullKind = o.value("fk").toInt(kind);
    const auto plain = unb64(o.value("p"));
    if (!SyncCrypto::isKind(kind) || !SyncCrypto::isKind(fullKind) || !plain) return std::nullopt;
    const auto entry = SyncEntry::parse(*plain);
    if (!entry || !entry->isValid()) return std::nullopt;

    out.entry = *entry;
    out.kind = static_cast<Kind>(kind);
    out.fullKind = static_cast<Kind>(fullKind);
    out.once = o.value("o").toBool(false);
    out.tagKey = o.value("g").toString();
    for (const QJsonValue& v : o.value("pins").toArray()) out.pins << v.toString();
    out.plaintext = *plain;
    out.full = o.contains("f") ? unb64(o.value("f")).value_or(QByteArray()) : *plain;
    out.link = SyncLink::linkHash(out.entry, out.kind);
    if (out.tagKey.isEmpty()) return std::nullopt;
    return out;
}

QJsonObject SyncWriter::toJson() const {
    QJsonArray drafts;
    for (const Pending& p : drafts_) {
        QJsonObject d{ { "k", p.draft.key }, { "v", p.draft.value }, { "kind", static_cast<int>(p.draft.kind) },
                       { "t", p.t.toJson() } };
        if (p.draft.once) d["o"] = true;
        if (!p.pins.isEmpty()) d["pins"] = QJsonArray::fromStringList(p.pins);
        drafts.append(d);
    }

    // Kept and in flight alike go again as they are after a restart.
    QJsonArray sealed;
    for (const Out& out : inflight_ + retained_) sealed.append(outJson(out));

    QJsonObject obj{ { "c", static_cast<double>(head_.c) }, { "drafts", drafts }, { "sealed", sealed } };
    if (head_.c > 0) obj["h"] = b64(head_.hash);
    return obj;
}

std::optional<SyncWriter> SyncWriter::fromJson(const QString& deviceId, const QJsonObject& obj) {
    SyncWriter w(deviceId);

    const double c = obj.value("c").toDouble(-1);
    if (c < 0 || c > static_cast<double>(SyncEntry::kMaxCounter)) return std::nullopt;
    w.head_.c = static_cast<quint64>(c);
    if (w.head_.c > 0) {
        const auto h = unb64(obj.value("h"), SyncEntry::kHashBytes);
        if (!h) return std::nullopt;
        w.head_.hash = *h;
    }

    for (const QJsonValue& v : obj.value("sealed").toArray()) {
        const auto out = outFromJson(v.toObject());
        if (!out || out->entry.device != deviceId) return std::nullopt;
        w.retained_.append(*out);
    }
    std::stable_sort(w.retained_.begin(), w.retained_.end(),
                     [](const Out& a, const Out& b) { return a.entry.counter < b.entry.counter; });

    for (const QJsonValue& v : obj.value("drafts").toArray()) {
        const QJsonObject d = v.toObject();
        const auto t = Hlc::fromJson(d.value("t"));
        const int kind = d.value("kind").toInt();
        if (!t || !SyncCrypto::isKind(kind)) continue;
        SyncEntry::Draft draft{ d.value("k").toString(), d.value("v"), static_cast<Kind>(kind), d.value("o").toBool(false) };
        QStringList pins;
        for (const QJsonValue& p : d.value("pins").toArray()) pins << p.toString();
        w.enqueue(draft, *t, pins);
    }
    return w;
}

}
