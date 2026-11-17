#include "SyncEntry.h"
#include "PeerRef.h"

#include <QJsonDocument>
#include <QStringList>

#include <algorithm>
#include <limits>

namespace synapsys::network {

namespace {
    constexpr qint64 kMaxMs = 9007199254740992LL;   ///< 2^53: JSON's exact integers.
    constexpr int kMaxPartChars = 256;

    /** @brief A non-negative integer as JSON carries it, at most @p max. */
    std::optional<quint64> strictInteger(const QJsonValue& value, quint64 max) {
        if (!value.isDouble()) return std::nullopt;
        const double v = value.toDouble();
        if (v < 0 || v > static_cast<double>(max) || v != static_cast<double>(static_cast<quint64>(v)))
            return std::nullopt;
        return static_cast<quint64>(v);
    }

    bool isDecimal(const QString& s) {
        if (s.isEmpty() || s.size() > 20) return false;
        return std::all_of(s.begin(), s.end(), [](QChar ch) { return ch >= QLatin1Char('0') && ch <= QLatin1Char('9'); });
    }

    /** @brief A key part: not empty, short, no control characters; no ':' unless it is the last part. */
    bool isPart(const QString& s, bool last) {
        if (s.isEmpty() || s.size() > kMaxPartChars) return false;
        for (QChar ch : s) {
            if (ch.unicode() < 0x20 || ch.unicode() == 0x7f) return false;
            if (!last && ch == QLatin1Char(':')) return false;
        }
        return true;
    }

    struct FamilyName {
        SyncKeys::Family family;
        const char* prefix;
        int parts;
    };

    constexpr FamilyName kFamilies[] = {
        { SyncKeys::Family::Read, "read", 2 },       { SyncKeys::Family::Saved, "saved", 1 },
        { SyncKeys::Family::Pin, "pin", 2 },         { SyncKeys::Family::Verified, "verified", 1 },
        { SyncKeys::Family::Agree, "agree", 1 },     { SyncKeys::Family::Note, "note", 1 },
        { SyncKeys::Family::Fav, "fav", 1 },         { SyncKeys::Family::Notify, "notify", 2 },
        { SyncKeys::Family::DevName, "devname", 1 }, { SyncKeys::Family::Msg, "msg", 2 },
        { SyncKeys::Family::Edit, "edit", 2 },       { SyncKeys::Family::Del, "del", 2 },
        { SyncKeys::Family::Sys, "sys", 1 },         { SyncKeys::Family::Ident, "ident", 1 },
        { SyncKeys::Family::Hint, "hint", 1 },       { SyncKeys::Family::Pref, "pref", 1 },
        { SyncKeys::Family::Friends, "friends", 1 },
    };

    QString build(const char* prefix, const QString& a, const QString& b = QString()) {
        // A ':' in a first part would move the split.
        if (!b.isNull() && a.contains(QLatin1Char(':'))) return {};
        const QString key = b.isNull() ? QStringLiteral("%1:%2").arg(QLatin1String(prefix), a)
                                       : QStringLiteral("%1:%2:%3").arg(QLatin1String(prefix), a, b);
        return SyncKeys::isValid(key) ? key : QString();
    }
}

// --- Hlc -------------------------------------------------------------------------

bool Hlc::isValid() const {
    return ms >= 0 && ms <= kMaxMs && SyncEntry::isDeviceId(d);
}

int Hlc::compare(const Hlc& a, const Hlc& b) {
    if (a.ms != b.ms) return a.ms < b.ms ? -1 : 1;
    if (a.n != b.n) return a.n < b.n ? -1 : 1;
    return QString::compare(a.d, b.d, Qt::CaseSensitive) < 0 ? -1 : (a.d == b.d ? 0 : 1);
}

QJsonObject Hlc::toJson() const {
    QJsonObject obj;
    obj["ms"] = static_cast<double>(ms);
    obj["n"] = static_cast<double>(n);
    obj["d"] = d;
    return obj;
}

std::optional<Hlc> Hlc::fromJson(const QJsonValue& value) {
    if (!value.isObject()) return std::nullopt;
    const QJsonObject obj = value.toObject();

    const std::optional<quint64> ms = strictInteger(obj.value("ms"), static_cast<quint64>(kMaxMs));
    const std::optional<quint64> n = strictInteger(obj.value("n"), std::numeric_limits<quint32>::max());
    if (!ms || !n || !obj.value("d").isString()) return std::nullopt;

    Hlc hlc;
    hlc.ms = static_cast<qint64>(*ms);
    hlc.n = static_cast<quint32>(*n);
    hlc.d = obj.value("d").toString();
    if (!hlc.isValid()) return std::nullopt;
    return hlc;
}

// --- HlcClock --------------------------------------------------------------------

HlcClock::HlcClock(const QString& deviceId, const Hlc& last)
    : deviceId_(deviceId), last_(last)
{
    last_.d = deviceId;
}

Hlc HlcClock::tick(qint64 wallMs) {
    Hlc next;
    next.d = deviceId_;
    const qint64 wall = std::clamp<qint64>(wallMs, 0, kMaxMs);

    // Far behind the last value: from just after the wall clock, so readers take it.
    if (last_.ms - wall > kMaxBehindMs) {
        next.ms = std::min(wall + kClampAheadMs, kMaxMs);
        next.n = 0;
        last_ = next;
        return next;
    }
    next.ms = std::max(wall, last_.ms);

    // One more within the same ms; a full counter moves on to the next ms.
    if (next.ms == last_.ms) {
        if (last_.n == std::numeric_limits<quint32>::max()) {
            next.ms = last_.ms + 1;
            next.n = 0;
        } else {
            next.n = last_.n + 1;
        }
    }
    last_ = next;
    return next;
}

Hlc HlcClock::merge(const Hlc& remote, qint64 wallMs) {
    const qint64 wall = std::clamp<qint64>(wallMs, 0, kMaxMs);
    const qint64 remoteMs = std::clamp<qint64>(remote.ms, 0, kMaxMs);

    Hlc next;
    next.d = deviceId_;
    next.ms = std::max({ wall, last_.ms, remoteMs });

    // After both: the larger counter of those at the same ms, plus one.
    quint32 base = 0;
    bool same = false;
    if (next.ms == last_.ms) {
        base = last_.n;
        same = true;
    }
    if (next.ms == remoteMs) {
        base = same ? std::max(base, remote.n) : remote.n;
        same = true;
    }
    if (same) {
        if (base == std::numeric_limits<quint32>::max()) {
            next.ms += 1;
            next.n = 0;
        } else {
            next.n = base + 1;
        }
    }
    last_ = next;
    return next;
}

// --- SyncEntry -------------------------------------------------------------------

bool SyncEntry::isDeviceId(const QString& id) {
    if (id.size() != 32) return false;
    return std::all_of(id.begin(), id.end(), [](QChar ch) {
        return (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) || (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'));
    });
}

bool SyncEntry::isValid() const {
    return isDeviceId(device) && counter >= 1 && counter <= kMaxCounter && prev.size() == kHashBytes
        && hlc.isValid() && SyncKeys::isValid(key);
}

QByteArray SyncEntry::serialize() const {
    QJsonObject obj;
    obj["d"] = device;
    obj["c"] = static_cast<double>(counter);
    obj["p"] = QString::fromLatin1(prev.toBase64());
    obj["t"] = hlc.toJson();
    obj["k"] = key;
    obj["v"] = value.isUndefined() ? QJsonValue(QJsonValue::Null) : value;
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

std::optional<SyncEntry> SyncEntry::parse(const QByteArray& plaintext) {
    if (plaintext.size() > SyncCrypto::kMaxPlainBytes) return std::nullopt;

    QJsonParseError error{};
    const QJsonDocument doc = QJsonDocument::fromJson(plaintext, &error);
    if (error.error != QJsonParseError::NoError || !doc.isObject()) return std::nullopt;
    const QJsonObject obj = doc.object();

    // Every field present and of its type; v may be null but must be there.
    if (!obj.value("d").isString() || !obj.value("k").isString() || !obj.value("p").isString() || !obj.contains("v"))
        return std::nullopt;
    const std::optional<quint64> counter = strictInteger(obj.value("c"), kMaxCounter);
    const std::optional<Hlc> hlc = Hlc::fromJson(obj.value("t"));
    if (!counter || !hlc) return std::nullopt;

    const auto prev = QByteArray::fromBase64Encoding(obj.value("p").toString().toLatin1(),
                                                     QByteArray::AbortOnBase64DecodingErrors);
    if (!prev) return std::nullopt;

    SyncEntry entry;
    entry.device = obj.value("d").toString();
    entry.counter = *counter;
    entry.prev = *prev;
    entry.hlc = *hlc;
    entry.key = obj.value("k").toString();
    entry.value = obj.value("v");
    if (!entry.isValid()) return std::nullopt;
    return entry;
}

QByteArray SyncEntry::hash(const QByteArray& plaintext) {
    return SyncCrypto::hash(plaintext);
}

SyncEntry SyncEntry::next(const Head& prevHead, const QString& deviceId, const Hlc& t, const Draft& draft) {
    const bool headOk = prevHead.c == 0 ? prevHead.hash.isEmpty() || prevHead.hash.size() == kHashBytes
                                        : prevHead.hash.size() == kHashBytes;
    if (!headOk || prevHead.c >= kMaxCounter || !isDeviceId(deviceId) || !t.isValid() || !draft.isValid())
        return {};

    SyncEntry entry;
    entry.device = deviceId;
    entry.counter = prevHead.c + 1;
    entry.prev = prevHead.c == 0 ? QByteArray(kHashBytes, 0) : prevHead.hash;
    entry.hlc = t;
    entry.key = draft.key;
    entry.value = draft.value.isUndefined() ? QJsonValue(QJsonValue::Null) : draft.value;
    return entry;
}

SyncEntry::Draft SyncEntry::item(const QString& key, const QJsonValue& value) {
    const std::optional<SyncKeys::Family> family = SyncKeys::family(key);
    if (!family || SyncKeys::isMessageFamily(*family)) return {};
    return Draft{ key, value, SyncCrypto::Kind::Item, false };
}

SyncEntry::Draft SyncEntry::message(const QString& peerUserId, const QString& messageId, const QJsonObject& record) {
    const QString key = SyncKeys::msg(peerUserId, messageId);
    if (key.isEmpty() || record.isEmpty()) return {};
    return Draft{ key, record, SyncCrypto::Kind::Message, true };
}

SyncEntry::Draft SyncEntry::edit(const QString& peerUserId, const QString& messageId, const QString& body,
                                 qint64 editedAtMs) {
    const QString key = SyncKeys::edit(peerUserId, messageId);
    if (key.isEmpty() || editedAtMs < 0) return {};

    QJsonObject value;
    value["body"] = body;
    value["ts"] = static_cast<double>(editedAtMs);
    return Draft{ key, value, SyncCrypto::Kind::Message, false };
}

SyncEntry::Draft SyncEntry::removal(const QString& peerUserId, const QString& messageId, qint64 deletedAtMs) {
    const QString key = SyncKeys::del(peerUserId, messageId);
    if (key.isEmpty() || deletedAtMs < 0) return {};

    QJsonObject value;
    value["ts"] = static_cast<double>(deletedAtMs);
    return Draft{ key, value, SyncCrypto::Kind::Message, true };
}

// --- SyncKeys --------------------------------------------------------------------

std::optional<SyncKeys::Family> SyncKeys::family(const QString& key) {
    if (key.isEmpty() || key.toUtf8().size() > kMaxKeyBytes) return std::nullopt;

    const int first = key.indexOf(QLatin1Char(':'));
    if (first <= 0) return std::nullopt;
    const QString prefix = key.left(first);
    const QString rest = key.mid(first + 1);

    for (const FamilyName& f : kFamilies) {
        if (prefix != QLatin1String(f.prefix)) continue;

        // The parts: one, or two with the first free of ':'.
        QString a = rest;
        QString b;
        if (f.parts == 2) {
            const int split = rest.indexOf(QLatin1Char(':'));
            if (split <= 0) return std::nullopt;
            a = rest.left(split);
            b = rest.mid(split + 1);
            if (!isPart(a, false) || !isPart(b, true)) return std::nullopt;
        } else if (!isPart(a, true)) {
            return std::nullopt;
        }

        // What each family's parts must be.
        switch (f.family) {
        case Family::Read:
            if (a != QLatin1String("channel") && a != QLatin1String("dm")) return std::nullopt;
            break;
        case Family::Note:
            if (!isDecimal(a)) return std::nullopt;
            break;
        case Family::Verified:
        case Family::Agree:
        case Family::Hint:
            // A DM peer: on this server, or on a linked one (PeerRef.h, 17g-2).
            if (!isDecimal(a) && !peer::isRemote(a)) return std::nullopt;
            break;
        case Family::DevName:
            if (!SyncEntry::isDeviceId(a)) return std::nullopt;
            break;
        case Family::Sys:
            if (a != QLatin1String("history")) return std::nullopt;
            break;
        case Family::Ident:
            if (a != QLatin1String("dm")) return std::nullopt;
            break;
        case Family::Pref:
            if (a != QLatin1String("verifiedOnly")) return std::nullopt;
            break;
        case Family::Friends:
            if (a != QLatin1String("list")) return std::nullopt;
            break;
        case Family::Msg:
        case Family::Edit:
        case Family::Del:
            if (!isDecimal(a) && !peer::isRemote(a)) return std::nullopt;
            break;
        default:
            break;
        }
        return f.family;
    }
    return std::nullopt;   // unknown, "ackeys:" among them
}

bool SyncKeys::isMessageFamily(Family family) {
    return family == Family::Msg || family == Family::Edit || family == Family::Del;
}

bool SyncKeys::isMessageKey(const QString& key) {
    const std::optional<Family> f = family(key);
    return f && isMessageFamily(*f);
}

std::optional<SyncKeys::MessageRef> SyncKeys::messageRef(const QString& key) {
    const std::optional<Family> f = family(key);
    if (!f || !isMessageFamily(*f)) return std::nullopt;

    const QString rest = key.mid(key.indexOf(QLatin1Char(':')) + 1);
    const int split = rest.indexOf(QLatin1Char(':'));
    return MessageRef{ *f, rest.left(split), rest.mid(split + 1) };
}

QString SyncKeys::read(const QString& scope, const QString& id) { return build("read", scope, id); }
QString SyncKeys::saved(const QString& messageId) { return build("saved", messageId); }
QString SyncKeys::pin(const QString& conversation, const QString& messageId) { return build("pin", conversation, messageId); }
QString SyncKeys::verified(const QString& userId) { return build("verified", userId); }
QString SyncKeys::agree(const QString& userId) { return build("agree", userId); }
QString SyncKeys::note(const QString& userId) { return build("note", userId); }
QString SyncKeys::fav(const QString& channelId) { return build("fav", channelId); }
QString SyncKeys::notify(const QString& scope, const QString& id) { return build("notify", scope, id); }
QString SyncKeys::devname(const QString& deviceId) { return build("devname", deviceId); }
QString SyncKeys::msg(const QString& peerUserId, const QString& messageId) { return build("msg", peerUserId, messageId); }
QString SyncKeys::edit(const QString& peerUserId, const QString& messageId) { return build("edit", peerUserId, messageId); }
QString SyncKeys::del(const QString& peerUserId, const QString& messageId) { return build("del", peerUserId, messageId); }
QString SyncKeys::sys(const QString& name) { return build("sys", name); }
QString SyncKeys::ident() { return build("ident", QStringLiteral("dm")); }
QString SyncKeys::hint(const QString& userId) { return build("hint", userId); }
QString SyncKeys::pref(const QString& name) { return build("pref", name); }
QString SyncKeys::friends() { return build("friends", QStringLiteral("list")); }

} // namespace synapsys::network
