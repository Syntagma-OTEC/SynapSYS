/**
 * @file HubWire.cpp
 * @brief Implementation of HubWire.h.
 * @author SashexSRB
 */

#include "HubWire.h"

#include "src/model/Expressions.h"
#include "src/model/PeerRef.h"
#include "src/model/User.h"
#include "src/shared/SecureProtocol.h"
#include "src/content/MessageMarkup.h"
#include "src/content/TextSanitize.h"

#include <QRegularExpression>
#include <QSet>

#include <sodium.h>

#include <algorithm>
#include <cmath>

namespace synapsys::controller::hubwire {

namespace {

    /** @return A whole number from a frame, within [lo, hi]; @p fallback for anything else. */
    qint64 boundedInt(const QJsonValue& v, qint64 lo, qint64 hi, qint64 fallback = 0) {
        if (!v.isDouble()) return fallback;
        const double d = v.toDouble();
        if (!std::isfinite(d) || d != std::floor(d) || d < double(lo) || d > double(hi)) return fallback;
        return static_cast<qint64>(d);
    }

    /** @return A time in ms from a frame: 0 for anything outside 0 .. year 3000. */
    qint64 timeOf(const QJsonValue& v) { return boundedInt(v, 0, 32503680000000LL); }

    /** @return A count from a frame: 0 .. @p hi. */
    int countOf(const QJsonValue& v, int hi) { return static_cast<int>(boundedInt(v, 0, hi)); }

    /** @return Base64 decoded strictly, at most @p maxBytes; empty for anything else. */
    QByteArray base64Of(const QJsonValue& v, int maxBytes) {
        if (!v.isString()) return {};
        const QString s = v.toString();
        if (s.size() > (maxBytes + 2) / 3 * 4 + 4) return {};
        const auto decoded = QByteArray::fromBase64Encoding(s.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded || decoded.decoded.size() > maxBytes) return {};
        return decoded.decoded;
    }

    /**
     * @return A post's text from a frame as it came, at most kTextMax UTF-16 units as the server and the composer count
     *; anything longer is refused whole, never cut (the text is signed: a cut one could not
     *         verify, and a longer one costs memory and layout in every list it is held in).
     */
    QString textOf(const QJsonValue& v) {
        if (!v.isString()) return {};
        const QString s = v.toString();
        if (s.size() > kTextMax) return {};
        return s;
    }

    /** @return An avatar or icon hash: 64 lower-case hex digits, or empty. */
    QString hashOf(const QJsonValue& v) {
        const QString s = v.toString();
        return model::ids::isLowerHex(s, 64) ? s : QString();
    }

    const char* const kOps[] = { "post", "edit", "delete", "react", "unreact",
                                 "reply", "remove", "pin", "unpin", "role", "kick", "ban", "unban", "channel",
                                 "move", "movecancel" };

    /** @return A member as a frame names them: {fp (64 hex, or empty for this server), userId}; nullopt otherwise. */
    std::optional<QPair<QString, QString>> memberOf(const QJsonValue& v) {
        const QJsonObject o = v.toObject();
        const QString fp = o.value(QLatin1String("fp")).toString();
        const QString id = userIdOf(o.value(QLatin1String("userId")));
        if (!isHostFp(fp) || id.isEmpty()) return std::nullopt;
        return qMakePair(fp, id);
    }
}

bool isOp(const QString& op) {
    for (const char* known : kOps)
        if (op == QLatin1String(known)) return true;
    return false;
}

bool isHubAct(const QString& op) {
    return op == QLatin1String("role") || op == QLatin1String("kick") || op == QLatin1String("ban") || op == QLatin1String("unban")
        || op == QLatin1String("channel") || op == QLatin1String("move") || op == QLatin1String("movecancel");
}

std::optional<Rank> rankOf(const QString& word) {
    if (word == QLatin1String("owner")) return Rank::Owner;
    if (word == QLatin1String("admin")) return Rank::Admin;
    if (word == QLatin1String("moderator")) return Rank::Moderator;
    if (word == QLatin1String("member")) return Rank::Member;
    return std::nullopt;
}

QString rankWord(Rank rank) {
    switch (rank) {
        case Rank::Owner:     return QStringLiteral("owner");
        case Rank::Admin:     return QStringLiteral("admin");
        case Rank::Moderator: return QStringLiteral("moderator");
        case Rank::Member:    return QStringLiteral("member");
    }
    return QStringLiteral("member");
}

// --- Shapes ------------------------------------------------------------------------------------------------

bool isFingerprint(const QString& fp) { return model::ids::isLowerHex(fp, 64); }

QString userIdOf(const QJsonValue& value) {
    if (value.isString()) return model::ids::isUserId(value.toString()) ? value.toString() : QString();
    const qint64 n = boundedInt(value, 1, (1LL << 53));
    return n > 0 ? QString::number(n) : QString();
}

QString cleanName(const QString& text, int max) {
    return synapsys::text::displayName(text.left(max * 4), max);
}


quint64 standInNumber(const QString& fp, const QString& userId, const char* salt) {

    const QByteArray key = (salt ? QByteArray(salt) + ':' : QByteArray()) + memberKey(fp, userId).toUtf8();

    unsigned char h[8];

    crypto_generichash(h, sizeof(h), reinterpret_cast<const unsigned char*>(key.constData()), static_cast<unsigned long long>(key.size()),

                       nullptr, 0);

    quint64 n = 0;

    for (unsigned char b : h) n = (n << 8) | b;

    return (n & 0x3FFFFFFFFFFFFFFFULL) | 0x4000000000000000ULL;

}

bool isEmoji(const QString& emoji) {
    if (emoji.isEmpty() || emoji.toUtf8().size() > kEmojiBytesMax) return false;
    if (emoji.startsWith(QLatin1String("c:"))) return false;   // a server's own emoji means nothing on another
    return synapsys::model::expressions::isEmojiReaction(emoji);
}

QString newId() {
    unsigned char bytes[16];
    randombytes_buf(bytes, sizeof(bytes));
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(bytes), sizeof(bytes)).toHex());
}

std::optional<QVector<FileRef>> parseFiles(const QJsonValue& value) {
    QVector<FileRef> out;
    if (value.isUndefined() || value.isNull()) return out;
    if (!value.isArray()) return std::nullopt;
    const QJsonArray list = value.toArray();
    if (list.size() > kFilesMax) return std::nullopt;
    QSet<QString> seen;
    for (const QJsonValue& v : list) {
        const QJsonObject o = v.toObject();
        FileRef f;
        f.id = o.value(QLatin1String("id")).toString();
        f.hash = o.value(QLatin1String("hash")).toString();
        f.size = boundedInt(o.value(QLatin1String("size")), 1, (1LL << 53), 0);
        if (!model::ids::isHexId(f.id) || !isBlobHash(f.hash) || seen.contains(f.id)) return std::nullopt;
        seen.insert(f.id);
        out.append(f);
    }
    return out;
}

QString errorWord(const QJsonValue& value) {
    const QString s = value.toString();
    if (s.isEmpty() || s.size() > 32) return {};
    for (const QChar c : s)
        if (!((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('_')))
            return {};
    return s;
}

QString moveErrorWord(const QJsonObject& obj) {
    const QString error = errorWord(obj.value(QLatin1String("error")));
    if (error != QLatin1String("MOVE_FAILED")) return error;

    // Only the reasons the protocol names; any other stays the plain word.
    const QString reason = obj.value(QLatin1String("reason")).toString();
    for (const char* known : { "refused", "cancelled", "stalled", "limits", "invalid", "collision" })
        if (reason == QLatin1String(known)) return error + QLatin1Char('_') + reason.toUpper();
    return error;
}

// --- What the server says ----------------------------------------------------------------------------------

QString kindWord(model::ChannelType type) {
    switch (type) {
        case model::ChannelType::Announcements: return QStringLiteral("announcement");
        case model::ChannelType::Voice:         return QStringLiteral("voice");
        case model::ChannelType::Streaming:     return QStringLiteral("streaming");
        default:                                return QStringLiteral("text");
    }
}

std::optional<model::ChannelType> kindOf(const QString& word) {
    if (word == QLatin1String("text")) return model::ChannelType::Text;
    if (word == QLatin1String("announcement")) return model::ChannelType::Announcements;
    if (word == QLatin1String("voice")) return model::ChannelType::Voice;
    if (word == QLatin1String("streaming")) return model::ChannelType::Streaming;
    return std::nullopt;
}

std::optional<Channel> parseChannel(const QJsonObject& obj) {
    Channel c;
    c.id = obj.value(QLatin1String("id")).toString();
    if (!model::ids::isHexId(c.id)) return std::nullopt;
    c.name = cleanName(obj.value(QLatin1String("name")).toString(), kChannelNameMax);
    if (c.name.isEmpty()) return std::nullopt;
    const auto kind = kindOf(obj.value(QLatin1String("type")).toString());
    if (!kind) return std::nullopt;
    c.kind = *kind;
    c.announcement = c.kind == model::ChannelType::Announcements;
    if (c.kind == model::ChannelType::Streaming)
        c.maxStreams = static_cast<int>(boundedInt(obj.value(QLatin1String("maxStreams")), 1, kStreamsMax, kStreamsDefault));
    c.position = countOf(obj.value(QLatin1String("position")), 10000);
    c.last = boundedInt(obj.value(QLatin1String("last")), 0, (1LL << 53));
    return c;
}

QVector<Channel> parseChannels(const QJsonArray& list) {
    QVector<Channel> out;
    QSet<QString> seen;
    for (const QJsonValue& v : list) {
        if (out.size() >= kChannelsMax) break;
        const auto c = parseChannel(v.toObject());
        if (!c || seen.contains(c->id)) continue;
        seen.insert(c->id);
        out.append(*c);
    }
    std::stable_sort(out.begin(), out.end(), [](const Channel& a, const Channel& b) { return a.position < b.position; });
    return out;
}

std::optional<Hub> parseHub(const QJsonObject& obj) {
    Hub h;
    h.hostFp = obj.value(QLatin1String("hostFp")).toString();
    h.hub = obj.value(QLatin1String("hub")).toString();
    if (!isHostFp(h.hostFp) || !model::ids::isHexId(h.hub)) return std::nullopt;
    h.hostAlias = cleanName(obj.value(QLatin1String("hostAlias")).toString(), kNameMax);
    h.name = cleanName(obj.value(QLatin1String("name")).toString(), kNameMax);
    if (h.name.isEmpty()) return std::nullopt;
    h.description = synapsys::text::withoutControlsKeepingLines(obj.value(QLatin1String("description")).toString().left(kDescriptionMax * 4),
                                                                kDescriptionMax);
    h.servers = countOf(obj.value(QLatin1String("servers")), kServersMax * 4);
    h.members = countOf(obj.value(QLatin1String("members")), kMembersMax * 4);
    h.channelCount = static_cast<int>(boundedInt(obj.value(QLatin1String("channelCount")), 0, kChannelsMax, -1));
    h.maxFileMb = static_cast<int>(boundedInt(obj.value(QLatin1String("maxFileMb")), 0, 1000000, -1));
    h.joined = obj.value(QLatin1String("joined")).toBool();
    h.joining = !h.joined && obj.value(QLatin1String("joining")).toBool();
    h.mayJoin = obj.value(QLatin1String("mayJoin")).toBool(true);
    h.up = h.hostFp.isEmpty() || obj.value(QLatin1String("up")).toBool(true);
    h.since = timeOf(obj.value(QLatin1String("since")));
    if (h.joined) h.channels = parseChannels(obj.value(QLatin1String("channels")).toArray());

    // A move on its way (protocol 68): only one to a server by its fingerprint, in a state the protocol names.
    if (const QJsonValue moving = obj.value(QLatin1String("moving")); moving.isObject()) {
        const QJsonObject m = moving.toObject();
        Hub::Moving mv;
        mv.to = m.value(QLatin1String("to")).toString();
        mv.alias = cleanName(m.value(QLatin1String("alias")).toString(), kNameMax);
        mv.state = m.value(QLatin1String("state")).toString();
        mv.total = boundedInt(m.value(QLatin1String("total")), 0, (1LL << 53));
        mv.done = std::min(boundedInt(m.value(QLatin1String("done")), 0, (1LL << 53)), mv.total);
        mv.leaving = !h.hostFp.isEmpty() && m.value(QLatin1String("leaving")).toBool();
        if (isFingerprint(mv.to)
            && (mv.state == QLatin1String("asked") || mv.state == QLatin1String("copying") || mv.state == QLatin1String("switching")))
            h.moving = mv;
    }
    return h;
}

QVector<Hub> parseHubList(const QJsonArray& list) {
    QVector<Hub> out;
    QSet<QString> seen;
    for (const QJsonValue& v : list) {
        if (out.size() >= kHubsMax) break;
        const auto h = parseHub(v.toObject());
        if (!h || seen.contains(h->key())) continue;
        seen.insert(h->key());
        out.append(*h);
    }
    return out;
}

std::optional<Post> parsePost(const QJsonObject& obj) {
    Post p;
    p.seq = boundedInt(obj.value(QLatin1String("seq")), 1, (1LL << 53));
    p.postId = obj.value(QLatin1String("postId")).toString();
    if (p.seq <= 0 || !model::ids::isHexId(p.postId)) return std::nullopt;
    const QJsonObject author = obj.value(QLatin1String("author")).toObject();
    p.authorFp = author.value(QLatin1String("fp")).toString();
    p.authorId = userIdOf(author.value(QLatin1String("userId")));
    if (!isHostFp(p.authorFp) || p.authorId.isEmpty()) return std::nullopt;

    // Signed for a former host (protocol 68): the fingerprint of the key it binds, or nothing at all.
    if (obj.contains(QLatin1String("host"))) {
        p.host = obj.value(QLatin1String("host")).toString();
        if (!isFingerprint(p.host)) return std::nullopt;
    }

    // A reply names its root; a root says how many replies its thread holds (E6). A reply is never a root. A main post's
    // thread may come as null: none.
    if (const QJsonValue thread = obj.value(QLatin1String("thread")); !thread.isNull() && !thread.isUndefined()) {
        p.thread = obj.value(QLatin1String("thread")).toString();
        if (!model::ids::isHexId(p.thread) || p.thread == p.postId) return std::nullopt;
    }
    if (!p.isReply()) {
        const QJsonObject replies = obj.value(QLatin1String("replies")).toObject();
        p.replies = countOf(replies.value(QLatin1String("count")), 1000000);
        p.repliesLast = p.replies > 0 ? timeOf(replies.value(QLatin1String("last"))) : 0;
        p.pinned = obj.value(QLatin1String("pinned")).toBool();
    }

    // Taken down by a moderator or with a ban (E4): like a deleted post, nothing of it is kept or shown.
    if (obj.contains(QLatin1String("removed"))) {
        p.removed = true;
        p.pinned = false;
        // Protocol 68: the host its signature binds. A removal hides the post whatever its signature says and this client
        // names no remover, so nothing is checked under it; a malformed one is not kept (the post stays removed).
        const QString removedHost = obj.value(QLatin1String("removed")).toObject().value(QLatin1String("host")).toString();
        if (isFingerprint(removedHost)) p.removedHost = removedHost;
        return p;
    }

    // A deleted post keeps seq, postId, author and its signed delete, nothing else.
    if (obj.contains(QLatin1String("del"))) {
        const QJsonObject del = obj.value(QLatin1String("del")).toObject();
        p.deleted = true;
        p.pinned = false;
        p.delTime = timeOf(del.value(QLatin1String("time")));
        p.delSig = base64Of(del.value(QLatin1String("sig")), 64);
        if (p.delSig.size() != 64) return std::nullopt;
        if (del.contains(QLatin1String("host"))) {
            p.delHost = del.value(QLatin1String("host")).toString();
            if (!isFingerprint(p.delHost)) return std::nullopt;
        }
        return p;
    }

    p.time = timeOf(obj.value(QLatin1String("time")));
    p.stored = timeOf(obj.value(QLatin1String("stored")));
    p.text = textOf(obj.value(QLatin1String("text")));
    p.sig = base64Of(obj.value(QLatin1String("sig")), 64);
    if (p.sig.size() != 64) return std::nullopt;

    // Its files (protocol 66): signed with it, so a list that does not read makes the post not read.
    const auto files = parseFiles(obj.value(QLatin1String("files")));
    if (!files) return std::nullopt;
    p.files = *files;
    if (obj.contains(QLatin1String("edit"))) {
        const QJsonObject edit = obj.value(QLatin1String("edit")).toObject();
        p.edited = true;
        p.editTime = timeOf(edit.value(QLatin1String("time")));
        p.editText = textOf(edit.value(QLatin1String("text")));
        p.editSig = base64Of(edit.value(QLatin1String("sig")), 64);
        if (p.editSig.size() != 64) return std::nullopt;
        // Made under a former host (protocol 68): its own host, as the post's.
        if (edit.contains(QLatin1String("host"))) {
            p.editHost = edit.value(QLatin1String("host")).toString();
            if (!isFingerprint(p.editHost)) return std::nullopt;
        }
        // What the edit kept (absent: none), only files of the post: an edit never adds one.
        const auto kept = parseFiles(edit.value(QLatin1String("files")));
        if (!kept) return std::nullopt;
        for (const FileRef& f : *kept)
            if (std::none_of(p.files.begin(), p.files.end(), [&](const FileRef& x) { return x == f; })) return std::nullopt;
        p.editFiles = *kept;
    }

    // Counts as the host keeps them, each emoji once, at most kDistinctEmojiMax.
    QSet<QString> seen;
    for (const QJsonValue& v : obj.value(QLatin1String("reactions")).toArray()) {
        if (p.reactions.size() >= kDistinctEmojiMax) break;
        const QJsonObject r = v.toObject();
        Reaction reaction;
        reaction.emoji = r.value(QLatin1String("emoji")).toString();
        reaction.count = countOf(r.value(QLatin1String("count")), kMembersMax);
        reaction.mine = r.value(QLatin1String("mine")).toBool();
        if (!isEmoji(reaction.emoji) || reaction.count <= 0 || seen.contains(reaction.emoji)) continue;
        seen.insert(reaction.emoji);
        p.reactions.append(reaction);
    }
    return p;
}

std::optional<Card> parseCard(const QJsonObject& obj) {
    Card c;
    c.fp = obj.value(QLatin1String("fp")).toString();
    c.userId = userIdOf(obj.value(QLatin1String("userId")));
    if (!isHostFp(c.fp) || c.userId.isEmpty()) return std::nullopt;
    // The username is signed as the home server wrote it: kept exactly, but only a sane one.
    c.username = obj.value(QLatin1String("username")).toString();
    if (c.username.isEmpty() || c.username.size() > 64 || c.username != synapsys::text::withoutControls(c.username)) return std::nullopt;
    // Both are signed now: kept as they came, and only a clean name and a well-formed hash are taken at all.
    c.displayName = obj.value(QLatin1String("displayName")).toString();
    if (c.displayName.size() > 64 * 2 || c.displayName != cleanName(c.displayName, 64)) return std::nullopt;
    c.avatarHash = obj.value(QLatin1String("avatarHash")).toString();
    if (!c.avatarHash.isEmpty() && !model::ids::isLowerHex(c.avatarHash, 64)) return std::nullopt;
    c.signPub = base64Of(obj.value(QLatin1String("signPub")), 32);
    c.issuedAt = timeOf(obj.value(QLatin1String("issuedAt")));
    c.cardSig = base64Of(obj.value(QLatin1String("cardSig")), 64);
    if (c.signPub.size() != 32 || c.cardSig.size() != 64) return std::nullopt;

    // Issued for a former host (protocol 68): the fingerprint of the key it binds, or nothing at all.
    if (obj.contains(QLatin1String("host"))) {
        c.host = obj.value(QLatin1String("host")).toString();
        if (!isFingerprint(c.host)) return std::nullopt;
    }

    // A server that left the hub: its key as the host kept it; keyForServer() holds it to the fingerprint.
    if (obj.contains(QLatin1String("serverKey"))) {
        c.serverKey = base64Of(obj.value(QLatin1String("serverKey")), 32);
        if (c.serverKey.size() != 32) return std::nullopt;
    }

    c.bannerHash = obj.value(QLatin1String("bannerHash")).toString();
    c.bio = obj.value(QLatin1String("bio")).toString();
    c.customStatus = obj.value(QLatin1String("customStatus")).toString();
    if ((!c.bannerHash.isEmpty() && !model::ids::isLowerHex(c.bannerHash, 64)) || c.bio.size() > model::User::kBioMaxLength
        || c.customStatus.size() > model::User::kStatusMaxLength)
        return std::nullopt;
    return c;
}

std::optional<ServerEntry> parseServer(const QJsonObject& obj) {
    ServerEntry s;
    s.fp = obj.value(QLatin1String("fp")).toString();
    if (!isHostFp(s.fp)) return std::nullopt;
    s.alias = cleanName(obj.value(QLatin1String("alias")).toString(), kNameMax);
    s.serverKey = base64Of(obj.value(QLatin1String("serverKey")), 32);
    if (!s.serverKey.isEmpty() && s.serverKey.size() != 32) s.serverKey.clear();
    s.name = cleanName(obj.value(QLatin1String("name")).toString(), kNameMax);
    s.iconHash = hashOf(obj.value(QLatin1String("iconHash")));
    s.members = countOf(obj.value(QLatin1String("members")), kMembersMax * 4);
    s.host = obj.value(QLatin1String("host")).toBool();
    s.viaHost = obj.value(QLatin1String("viaHost")).toBool();
    return s;
}

Members parseMembers(const QJsonObject& obj) {
    Members m;
    m.total = countOf(obj.value(QLatin1String("total")), kMembersMax * 4);
    for (const QJsonValue& v : obj.value(QLatin1String("admins")).toArray()) {
        if (m.admins.size() >= 16) break;
        const QJsonObject a = v.toObject();
        const QString fp = a.value(QLatin1String("fp")).toString();
        const QString id = userIdOf(a.value(QLatin1String("userId")));
        if (isHostFp(fp) && !id.isEmpty()) m.admins.append(memberKey(fp, id));
    }
    m.roles = parseRoleList(obj.value(QLatin1String("roles")).toArray());
    QSet<QString> seen;
    for (const QJsonValue& v : obj.value(QLatin1String("servers")).toArray()) {
        if (m.servers.size() >= kServersMax) break;
        const auto s = parseServer(v.toObject());
        if (!s || seen.contains(s->fp)) continue;
        seen.insert(s->fp);
        m.servers.append(*s);
    }
    seen.clear();
    for (const QJsonValue& v : obj.value(QLatin1String("members")).toArray()) {
        if (m.members.size() >= kMembersPage) break;
        const auto c = parseCard(v.toObject());
        if (!c || seen.contains(c->key())) continue;
        seen.insert(c->key());
        m.members.append(*c);
    }
    return m;
}

QHash<QString, Rank> parseRoleList(const QJsonArray& list) {
    QHash<QString, Rank> out;
    bool owner = false;
    for (const QJsonValue& v : list) {
        if (out.size() > kRoleHoldersMax) break;
        const auto member = memberOf(v);
        const auto rank = rankOf(v.toObject().value(QLatin1String("role")).toString());
        if (!member || !rank || *rank == Rank::Member) continue;
        const QString key = memberKey(member->first, member->second);
        if (out.contains(key)) continue;
        // One owner at most: a second one claimed is not believed.
        if (*rank == Rank::Owner) {
            if (owner) continue;
            owner = true;
        }
        out.insert(key, *rank);
    }
    return out;
}

Roles parseRoles(const QJsonObject& obj) {
    Roles r;
    r.roles = parseRoleList(obj.value(QLatin1String("roles")).toArray());
    QSet<QString> seen;
    for (const QJsonValue& v : obj.value(QLatin1String("bans")).toArray()) {
        if (r.bans.size() >= kBansShown) break;
        const auto member = memberOf(v);
        if (!member) continue;
        const QString key = memberKey(member->first, member->second);
        if (seen.contains(key)) continue;
        seen.insert(key);
        Ban b;
        b.fp = member->first;
        b.userId = member->second;
        if (const auto by = memberOf(v.toObject().value(QLatin1String("by")))) {
            b.byFp = by->first;
            b.byId = by->second;
        }
        b.at = timeOf(v.toObject().value(QLatin1String("at")));
        r.bans.append(b);
    }
    r.bansTotal = std::max(int(r.bans.size()), countOf(obj.value(QLatin1String("bansTotal")), 1000000));
    seen.clear();
    for (const QJsonValue& v : obj.value(QLatin1String("cards")).toArray()) {
        if (r.cards.size() >= kRoleHoldersMax * 2 + kBansShown) break;
        const auto c = parseCard(v.toObject());
        if (!c || seen.contains(c->key())) continue;
        seen.insert(c->key());
        r.cards.append(*c);
    }
    return r;
}

Admin parseAdmin(const QJsonObject& obj) {
    Admin a;
    a.maxHosted = static_cast<int>(boundedInt(obj.value(QLatin1String("maxHosted")), 0, 1000, 8));
    a.maxMembers = static_cast<int>(boundedInt(obj.value(QLatin1String("maxMembers")), 0, 1000000, 5000));
    a.maxServers = static_cast<int>(boundedInt(obj.value(QLatin1String("maxServers")), 0, 1000, 32));
    for (const QJsonValue& v : obj.value(QLatin1String("invites")).toArray()) {
        if (a.invites.size() >= kHubsMax) break;
        const QJsonObject o = v.toObject();
        Admin::Invite i{ o.value(QLatin1String("hostFp")).toString(), cleanName(o.value(QLatin1String("hostAlias")).toString(), kNameMax),
                         o.value(QLatin1String("hub")).toString(), cleanName(o.value(QLatin1String("name")).toString(), kNameMax),
                         countOf(o.value(QLatin1String("servers")), kServersMax * 4), timeOf(o.value(QLatin1String("invitedAt"))) };
        if (isFingerprint(i.hostFp) && model::ids::isHexId(i.hub) && !i.name.isEmpty()) a.invites.append(i);
    }
    for (const QJsonValue& v : obj.value(QLatin1String("taking")).toArray()) {
        if (a.taking.size() >= kHubsMax) break;
        const QJsonObject o = v.toObject();
        Admin::Taking t{ o.value(QLatin1String("hostFp")).toString(), cleanName(o.value(QLatin1String("hostAlias")).toString(), kNameMax),
                         o.value(QLatin1String("hub")).toString(), cleanName(o.value(QLatin1String("name")).toString(), kNameMax),
                         countOf(o.value(QLatin1String("servers")), kServersMax * 4),
                         countOf(o.value(QLatin1String("localMembers")), kMembersMax * 4),
                         o.value(QLatin1String("mayJoin")).toBool(true), o.value(QLatin1String("up")).toBool(true) };
        if (isFingerprint(t.hostFp) && model::ids::isHexId(t.hub) && !t.name.isEmpty()) a.taking.append(t);
    }
    for (const QJsonValue& v : obj.value(QLatin1String("hosted")).toArray()) {
        if (a.hosted.size() >= kHubsMax) break;
        const QJsonObject o = v.toObject();
        Admin::Hosted h;
        h.hub = o.value(QLatin1String("hub")).toString();
        h.name = cleanName(o.value(QLatin1String("name")).toString(), kNameMax);
        h.description = synapsys::text::withoutControlsKeepingLines(o.value(QLatin1String("description")).toString().left(kDescriptionMax * 4),
                                                                    kDescriptionMax);
        h.members = countOf(o.value(QLatin1String("members")), kMembersMax * 4);
        h.channels = parseChannels(o.value(QLatin1String("channels")).toArray());
        for (const QJsonValue& sv : o.value(QLatin1String("servers")).toArray()) {
            if (h.servers.size() >= kServersMax) break;
            const QJsonObject so = sv.toObject();
            HostedServer s{ so.value(QLatin1String("fp")).toString(), cleanName(so.value(QLatin1String("alias")).toString(), kNameMax),
                            so.value(QLatin1String("state")).toString(), countOf(so.value(QLatin1String("members")), kMembersMax * 4),
                            timeOf(so.value(QLatin1String("since"))) };
            if (!isHostFp(s.fp)) continue;
            if (s.state != QLatin1String("host") && s.state != QLatin1String("invited") && s.state != QLatin1String("member")) continue;
            h.servers.append(s);
        }
        h.posts = boundedInt(o.value(QLatin1String("posts")), 0, (1LL << 53));
        h.bytes = boundedInt(o.value(QLatin1String("bytes")), 0, (1LL << 53));
        if (model::ids::isHexId(h.hub) && !h.name.isEmpty()) a.hosted.append(h);
    }

    // Moves (protocol 68): out of here and into here, each by a hub id and a server's fingerprint, in a state named.
    const auto stateOk = [](const QString& state) {
        return state == QLatin1String("asked") || state == QLatin1String("copying") || state == QLatin1String("switching");
    };
    const QJsonObject moves = obj.value(QLatin1String("moves")).toObject();
    for (const QJsonValue& v : moves.value(QLatin1String("outgoing")).toArray()) {
        if (a.outgoing.size() >= kHubsMax) break;
        const QJsonObject o = v.toObject();
        Admin::MoveOut m;
        m.hub = o.value(QLatin1String("hub")).toString();
        m.name = cleanName(o.value(QLatin1String("name")).toString(), kNameMax);
        m.to = o.value(QLatin1String("to")).toString();
        m.alias = cleanName(o.value(QLatin1String("alias")).toString(), kNameMax);
        m.state = o.value(QLatin1String("state")).toString();
        m.total = boundedInt(o.value(QLatin1String("total")), 0, (1LL << 53));
        m.done = std::min(boundedInt(o.value(QLatin1String("done")), 0, (1LL << 53)), m.total);
        m.by = o.value(QLatin1String("by")).toString() == QLatin1String("owner") ? QStringLiteral("owner") : QStringLiteral("operator");
        for (const QJsonValue& u : o.value(QLatin1String("unlinked")).toArray())
            if (isFingerprint(u.toString()) && m.unlinked.size() < kServersMax && !m.unlinked.contains(u.toString())) m.unlinked << u.toString();
        if (model::ids::isHexId(m.hub) && !m.name.isEmpty() && isFingerprint(m.to) && stateOk(m.state)) a.outgoing.append(m);
    }
    for (const QJsonValue& v : moves.value(QLatin1String("incoming")).toArray()) {
        if (a.incoming.size() >= kHubsMax) break;
        const QJsonObject o = v.toObject();
        Admin::MoveIn m;
        m.hostFp = o.value(QLatin1String("hostFp")).toString();
        m.hostAlias = cleanName(o.value(QLatin1String("hostAlias")).toString(), kNameMax);
        m.hub = o.value(QLatin1String("hub")).toString();
        m.name = cleanName(o.value(QLatin1String("name")).toString(), kNameMax);
        m.members = countOf(o.value(QLatin1String("members")), kMembersMax * 4);
        m.posts = boundedInt(o.value(QLatin1String("posts")), 0, (1LL << 53));
        m.bytes = boundedInt(o.value(QLatin1String("bytes")), 0, (1LL << 53));
        m.servers = countOf(o.value(QLatin1String("servers")), kServersMax * 4);
        m.state = o.value(QLatin1String("state")).toString();
        m.total = boundedInt(o.value(QLatin1String("total")), 0, (1LL << 53));
        m.done = std::min(boundedInt(o.value(QLatin1String("done")), 0, (1LL << 53)), m.total);
        for (const QJsonValue& u : o.value(QLatin1String("unlinked")).toArray())
            if (isFingerprint(u.toString()) && m.unlinked.size() < kServersMax && !m.unlinked.contains(u.toString())) m.unlinked << u.toString();
        if (isFingerprint(m.hostFp) && model::ids::isHexId(m.hub) && !m.name.isEmpty() && stateOk(m.state)) a.incoming.append(m);
    }
    return a;
}

// --- Signed acts -------------------------------------------------------------------------------------------

QByteArray payloadHash(const QByteArray& payload) {
    QByteArray out(32, 0);
    crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), 32, reinterpret_cast<const unsigned char*>(payload.constData()),
                       static_cast<unsigned long long>(payload.size()), nullptr, 0);
    return out;
}

QByteArray payloadOf(const QString& op, const QString& text, const QString& emoji) {
    if (op == QLatin1String("post") || op == QLatin1String("edit")) return text.toUtf8();
    if (op == QLatin1String("react") || op == QLatin1String("unreact")) return emoji.toUtf8();
    return {};
}

QByteArray filesSection(const QVector<FileRef>& files) {
    if (files.isEmpty()) return {};
    QByteArray out(1, '\0');
    for (const FileRef& f : files) out += (f.id + QLatin1Char(':') + f.hash + QLatin1Char('\n')).toLatin1();
    return out;
}

QByteArray payloadFor(const WaitingOp& op) {
    const auto member = [&] { return op.targetFp + QLatin1Char(':') + op.targetId; };
    if (op.op == QLatin1String("reply")) return (op.thread + op.text).toUtf8() + filesSection(op.files);
    if (op.op == QLatin1String("post") || op.op == QLatin1String("edit")) return op.text.toUtf8() + filesSection(op.files);
    if (op.op == QLatin1String("role")) return (member() + QLatin1Char(':') + op.role).toUtf8();
    if (op.op == QLatin1String("kick") || op.op == QLatin1String("unban")) return member().toUtf8();
    if (op.op == QLatin1String("ban")) return (member() + (op.removePosts ? QLatin1String(":1") : QLatin1String(":0"))).toUtf8();
    if (op.op == QLatin1String("channel")) {
        const QString position = op.position >= 0 ? QString::number(op.position) : QString();
        return QStringList{ op.sub, op.targetChannel, op.type, position, op.name }.join(QLatin1Char('\n')).toUtf8();
    }
    if (op.op == QLatin1String("move")) return (QLatin1String("move:") + op.targetFp).toUtf8();
    if (op.op == QLatin1String("movecancel")) return QByteArrayLiteral("movecancel");
    return payloadOf(op.op, op.text, op.emoji);
}

QByteArray actMessage(const Act& act) {
    if (act.hostKey.size() != 32 || act.authorServerKey.size() != 32 || !model::ids::isHexId(act.hub) || !model::ids::isHexId(act.channel)
        || !model::ids::isHexId(act.postId) || !model::ids::isUserId(act.authorUserId) || !isOp(act.op) || act.timeMs < 0)
        return {};
    return synapsys::network::hubPostMessage(act.hostKey, act.hub.toLatin1(), act.channel.toLatin1(), act.authorServerKey,
                                             act.authorUserId.toULongLong(), act.op.toLatin1(), act.postId.toLatin1(), act.timeMs,
                                             payloadHash(act.payload));
}

QByteArray signAct(const QByteArray& signPrivateKey, const Act& act) {
    if (signPrivateKey.size() != int(crypto_sign_SECRETKEYBYTES)) return {};
    const QByteArray msg = actMessage(act);
    if (msg.isEmpty()) return {};
    QByteArray sig(crypto_sign_BYTES, 0);
    crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr, reinterpret_cast<const unsigned char*>(msg.constData()),
                         static_cast<unsigned long long>(msg.size()), reinterpret_cast<const unsigned char*>(signPrivateKey.constData()));
    return sig;
}

bool verifyAct(const QByteArray& signPub, const Act& act, const QByteArray& sig) {
    if (signPub.size() != int(crypto_sign_PUBLICKEYBYTES) || sig.size() != int(crypto_sign_BYTES)) return false;
    const QByteArray msg = actMessage(act);
    if (msg.isEmpty()) return false;
    return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                       reinterpret_cast<const unsigned char*>(msg.constData()), static_cast<unsigned long long>(msg.size()),
                                       reinterpret_cast<const unsigned char*>(signPub.constData())) == 0;
}

bool verifyCard(const QByteArray& serverKey, const QByteArray& hostKey, const QString& hub, const Card& card) {
    if (serverKey.size() != 32 || hostKey.size() != 32 || !model::ids::isHexId(hub) || !model::ids::isUserId(card.userId) || card.signPub.size() != 32
        || card.cardSig.size() != 64)
        return false;
    const QByteArray msg = synapsys::network::hubMemberMessage(hostKey, hub.toLatin1(), serverKey, card.userId.toULongLong(),
                                                               card.username.toUtf8(), card.displayName.toUtf8(),
                                                               card.avatarHash.toLatin1(), card.signPub, card.issuedAt, card.bannerHash.toLatin1(),
                                                               card.bio.toUtf8(), card.customStatus.toUtf8());
    return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(card.cardSig.constData()),
                                       reinterpret_cast<const unsigned char*>(msg.constData()), static_cast<unsigned long long>(msg.size()),
                                       reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0;
}

bool keyMatches(const QByteArray& serverKey, const QString& fp) {
    if (serverKey.size() != 32) return false;
    unsigned char hash[32];
    crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(serverKey.constData()), 32, nullptr, 0);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(hash), 32).toHex()) == fp;
}

ServerKey keyForServer(const QString& fp, const QString& ownFp, const QByteArray& ownKey,
                       const std::function<QByteArray(const QString&)>& linkedKey, const QVector<ServerEntry>& reported) {
    if (fp.isEmpty() || fp == ownFp) return ownKey.size() == 32 ? ServerKey{ ownKey, KeySource::Own } : ServerKey{};

    // A server this one links with: its own key as PEERS has it, whatever the host reports for it.
    if (linkedKey) {
        const QByteArray key = linkedKey(fp);
        if (key.size() == 32) return { key, KeySource::Linked };
    }

    // Any other: only what the host vouches for, and only a key that matches the fingerprint the post names.
    for (const ServerEntry& s : reported) {
        if (s.fp != fp || !s.viaHost || s.serverKey.size() != 32) continue;
        if (!keyMatches(s.serverKey, fp)) return {};
        return { s.serverKey, KeySource::ViaHost };
    }
    return {};
}

Check checkPost(const Post& post, const QByteArray& hostKey, const QString& hub, const QString& channel, const Card* card,
                const ServerKey& authorKey) {
    if (!card) return Check::NoCard;
    if (authorKey.source == KeySource::Unknown || authorKey.key.size() != 32) return Check::NoKey;
    if (card->fp != post.authorFp || card->userId != post.authorId || !verifyCard(authorKey.key, hostKey, hub, *card))
        return Check::BadCard;

    Act act{ hostKey, hub, channel, authorKey.key, post.authorId, QString(), post.postId, 0, QByteArray() };
    if (post.deleted) {
        act.op = QStringLiteral("delete");
        act.timeMs = post.delTime;
        return verifyAct(card->signPub, act, post.delSig) ? Check::Valid : Check::BadSignature;
    }

    act.op = post.isReply() ? QStringLiteral("reply") : QStringLiteral("post");
    act.timeMs = post.time;
    act.payload = (post.isReply() ? (post.thread + post.text).toUtf8() : post.text.toUtf8()) + filesSection(post.files);
    if (!verifyAct(card->signPub, act, post.sig)) return Check::BadSignature;
    if (!post.edited) return Check::Valid;

    act.op = QStringLiteral("edit");
    act.timeMs = post.editTime;
    act.payload = post.editText.toUtf8() + filesSection(post.editFiles);
    return verifyAct(card->signPub, act, post.editSig) ? Check::Valid : Check::BadSignature;
}

Verdict verifyPost(const Post& post, const QByteArray& hostKey, const QString& hub, const QString& channel,
                   const QVector<Card>& cards, const ServerKey& authorKey) {
    return verifyPost(post, HostKeys{ hostKey, QString(), {} }, hub, channel, cards, authorKey);
}

Verdict verifyPost(const Post& post, const HostKeys& hosts, const QString& hub, const QString& channel,
                   const QVector<Card>& cards, const ServerKey& authorKey) {
    Verdict v;
    if (cards.isEmpty()) return v;
    if (authorKey.source == KeySource::Unknown || authorKey.key.size() != 32) {
        v.check = Check::NoKey;
        return v;
    }

    // The author's cards that verify, each under the host key it was issued for: their signing keys are the ones that may
    // sign for them.
    QVector<QByteArray> keys;
    for (const Card& c : cards)
        if (c.fp == post.authorFp && c.userId == post.authorId && verifyCard(authorKey.key, hosts.of(c.host), hub, c)) keys.append(c.signPub);
    if (keys.isEmpty()) {
        v.check = Check::BadCard;
        return v;
    }
    return verifyPostKeys(post, hosts, hub, channel, keys, authorKey);
}

Verdict verifyPostKeys(const Post& post, const HostKeys& hosts, const QString& hub, const QString& channel,
                       const QVector<QByteArray>& keys, const ServerKey& authorKey) {
    Verdict v;
    if (authorKey.source == KeySource::Unknown || authorKey.key.size() != 32) {
        v.check = Check::NoKey;
        return v;
    }
    if (keys.isEmpty()) {
        v.check = Check::BadCard;
        return v;
    }

    // The host keys an act may bind: the one the post names; an edit or a delete the one it names itself, or, naming none,
    // the current host's (made after a move) or the post's (made before it).
    const QByteArray postHost = hosts.of(post.host);
    const auto laterHosts = [&](const QString& named) {
        if (!named.isEmpty()) return QVector<QByteArray>{ hosts.of(named) };
        QVector<QByteArray> out{ hosts.current };
        if (postHost != hosts.current) out.append(postHost);
        return out;
    };
    const auto anyKey = [&](Act act, const QByteArray& sig, const QVector<QByteArray>& hostKeys) {
        for (const QByteArray& h : hostKeys) {
            if (h.size() != 32) continue;
            act.hostKey = h;
            for (const QByteArray& k : keys)
                if (verifyAct(k, act, sig)) return true;
        }
        return false;
    };

    Act act{ postHost, hub, channel, authorKey.key, post.authorId, QString(), post.postId, 0, QByteArray() };
    if (post.deleted) {
        act.op = QStringLiteral("delete");
        act.timeMs = post.delTime;
        v.deleteValid = anyKey(act, post.delSig, laterHosts(post.delHost));
        v.check = v.deleteValid ? Check::Valid : Check::BadSignature;
        return v;
    }
    act.op = post.isReply() ? QStringLiteral("reply") : QStringLiteral("post");
    act.timeMs = post.time;
    act.payload = (post.isReply() ? (post.thread + post.text).toUtf8() : post.text.toUtf8()) + filesSection(post.files);
    v.check = anyKey(act, post.sig, { postHost }) ? Check::Valid : Check::BadSignature;
    if (post.edited) {
        act.op = QStringLiteral("edit");
        act.timeMs = post.editTime;
        act.payload = post.editText.toUtf8() + filesSection(post.editFiles);
        v.editValid = anyKey(act, post.editSig, laterHosts(post.editHost));
    }
    return v;
}

QByteArray verdictKey(const Post& post, const HostKeys& hosts, const QString& hub, const QString& channel,
                      const QVector<QByteArray>& signKeys, const ServerKey& authorKey) {
    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, 32);

    // Each part with its length before it, so no two different sets of parts give the same bytes.
    const auto part = [&state](const QByteArray& bytes) {
        const quint32 n = quint32(bytes.size());
        const unsigned char size[4] = { uchar(n >> 24), uchar(n >> 16), uchar(n >> 8), uchar(n) };
        crypto_generichash_update(&state, size, sizeof(size));
        crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(bytes.constData()), static_cast<unsigned long long>(bytes.size()));
    };
    const auto number = [&part](qint64 n) { part(QByteArray::number(n)); };

    part(QByteArrayLiteral("SynapSYS/hub/verdict/v1"));
    part(hub.toUtf8());
    part(channel.toUtf8());
    part(authorKey.source == KeySource::Unknown ? QByteArray() : authorKey.key);
    number(signKeys.size());
    for (const QByteArray& k : signKeys) part(k);

    // The host keys each act may bind (what verifyPostKeys() looks up), not only the fingerprints it names.
    part(hosts.current);
    part(hosts.of(post.host));
    part(hosts.of(post.editHost));
    part(hosts.of(post.delHost));
    part(post.host.toLatin1());
    part(post.editHost.toLatin1());
    part(post.delHost.toLatin1());

    part(post.authorFp.toLatin1());
    part(post.authorId.toLatin1());
    part(post.postId.toLatin1());
    part(post.thread.toLatin1());
    number(post.time);
    part(post.text.toUtf8());
    part(filesSection(post.files));
    part(post.sig);
    number(post.edited ? 1 : 0);
    number(post.editTime);
    part(post.editText.toUtf8());
    part(filesSection(post.editFiles));
    part(post.editSig);
    number(post.deleted ? 1 : 0);
    number(post.delTime);
    part(post.delSig);

    QByteArray out(32, 0);
    crypto_generichash_final(&state, reinterpret_cast<unsigned char*>(out.data()), 32);
    return out;
}

std::optional<std::pair<Post, Check>> merge(const std::optional<std::pair<Post, Check>>& held, const Post& fresh, const Verdict& verdict) {
    const bool heldValid = held && held->second == Check::Valid && !held->first.deleted;

    // A delete: applied when it verifies; a forged one leaves the verified post as it was.
    if (fresh.deleted) {
        if (verdict.deleteValid) return std::nullopt;
        if (heldValid) return held;
        return std::nullopt;   // nothing verified to show
    }

    // The post's own act fails: one quiet row, unless a verified copy is held (the host cannot unsay it).
    if (verdict.check != Check::Valid) {
        if (heldValid) return held;
        Post failed = fresh;
        return std::make_pair(failed, verdict.check);
    }

    Post shown = fresh;
    if (shown.edited && !verdict.editValid) {
        // A forged edit: the last verified words stay (the held edit, or the post's own).
        if (heldValid && held->first.postId == fresh.postId && held->first.edited) {
            shown.edited = true;
            shown.editTime = held->first.editTime;
            shown.editText = held->first.editText;
            shown.editSig = held->first.editSig;
            shown.editFiles = held->first.editFiles;
            shown.editHost = held->first.editHost;
        } else {
            shown.edited = false;
            shown.editTime = 0;
            shown.editText.clear();
            shown.editSig.clear();
            shown.editFiles.clear();
            shown.editHost.clear();
        }
    }
    return std::make_pair(shown, Check::Valid);
}

QString vouchedName(const QString& alias, const QString& fp, const QStringList& taken) {
    const QString name = alias.isEmpty() ? fp.left(8) : alias;
    for (const QString& t : taken)
        if (!t.isEmpty() && t.compare(name, Qt::CaseInsensitive) == 0)
            return QStringLiteral("%1 (%2…)").arg(name, fp.left(4));
    return name;
}

// --- Small decisions ---------------------------------------------------------------------------------------

int badgePaletteIndex(const QByteArray& serverKey) {
    if (serverKey.isEmpty()) return 0;
    unsigned char hash[32];
    crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(serverKey.constData()),
                       static_cast<unsigned long long>(serverKey.size()), nullptr, 0);
    return hash[0] % 8;
}

QVector<ServerEntry> groupOrder(const QVector<ServerEntry>& servers, const QString& ownFp) {
    QVector<ServerEntry> own, host, rest;
    for (const ServerEntry& s : servers) {
        if (s.fp.isEmpty() || s.fp == ownFp) own.append(s);
        else if (s.host) host.append(s);
        else rest.append(s);
    }
    std::stable_sort(rest.begin(), rest.end(), [](const ServerEntry& a, const ServerEntry& b) {
        return a.alias.compare(b.alias, Qt::CaseInsensitive) < 0;
    });
    return own + host + rest;
}

// --- Acts waiting to send ----------------------------------------------------------------------------------

QJsonObject opBody(const WaitingOp& op) {
    QJsonObject body{ { "hostFp", op.hostFp }, { "hub", op.hub }, { "opId", op.opId }, { "op", op.op }, { "channel", op.channel },
                      { "postId", op.postId }, { "time", double(op.timeMs) }, { "sig", QString::fromLatin1(op.sig.toBase64()) } };
    if (op.op == QLatin1String("post") || op.op == QLatin1String("edit") || op.op == QLatin1String("reply")) body["text"] = op.text;
    if (op.op == QLatin1String("react") || op.op == QLatin1String("unreact")) body["emoji"] = op.emoji;
    if (op.op == QLatin1String("reply")) body["thread"] = op.thread;
    if (!op.files.isEmpty() && (op.op == QLatin1String("post") || op.op == QLatin1String("edit") || op.op == QLatin1String("reply"))) {
        QJsonArray files;
        for (const FileRef& f : op.files) files.append(QJsonObject{ { "id", f.id }, { "hash", f.hash } });
        body["files"] = files;
    }
    if (op.op == QLatin1String("role") || op.op == QLatin1String("kick") || op.op == QLatin1String("ban") || op.op == QLatin1String("unban"))
        body["target"] = QJsonObject{ { "fp", op.targetFp }, { "userId", op.targetId } };
    if (op.op == QLatin1String("role")) body["role"] = op.role;
    if (op.op == QLatin1String("ban")) body["removePosts"] = op.removePosts;
    if (op.op == QLatin1String("channel")) {
        body["sub"] = op.sub;
        if (!op.targetChannel.isEmpty()) body["target"] = op.targetChannel;
        if (!op.name.isEmpty()) body["name"] = op.name;
        if (!op.type.isEmpty()) body["type"] = op.type;
        if (op.position >= 0) body["position"] = op.position;
    }
    if (op.op == QLatin1String("move")) body["target"] = op.targetFp;
    return body;
}

namespace {
    /** @return Whether a protocol 65 act read back has the fields its op needs (the first ones are checked by the caller). */
    bool waitingShapeOk(const WaitingOp& op) {
        if (!op.files.isEmpty() && op.op != QLatin1String("post") && op.op != QLatin1String("edit") && op.op != QLatin1String("reply"))
            return false;
        if (op.op == QLatin1String("reply")) return model::ids::isHexId(op.thread) && op.thread != op.postId && textFits(op.text);
        if (isHubAct(op.op) && (op.channel != op.hub || op.postId != op.opId)) return false;
        if (op.op == QLatin1String("role"))
            return isFingerprint(op.targetFp) && model::ids::isUserId(op.targetId) && rankOf(op.role) && op.role != QLatin1String("owner");
        if (op.op == QLatin1String("kick") || op.op == QLatin1String("ban") || op.op == QLatin1String("unban"))
            return isFingerprint(op.targetFp) && model::ids::isUserId(op.targetId);
        if (op.op == QLatin1String("channel")) {
            if (op.sub == QLatin1String("add")) return !op.name.isEmpty() && kindOf(op.type).has_value();
            if (op.sub == QLatin1String("rename")) return model::ids::isHexId(op.targetChannel) && !op.name.isEmpty();
            if (op.sub == QLatin1String("remove")) return model::ids::isHexId(op.targetChannel);
            if (op.sub == QLatin1String("move")) return model::ids::isHexId(op.targetChannel) && op.position >= 0;
            return false;
        }
        if (op.op == QLatin1String("move")) return isFingerprint(op.targetFp);
        return true;
    }

    const char* stateWord(WaitingOp::State s) {
        switch (s) {
            case WaitingOp::State::Sending: return "sending";
            case WaitingOp::State::Queued:  return "queued";
            case WaitingOp::State::Expired: return "expired";
            case WaitingOp::State::Refused: return "refused";
        }
        return "sending";
    }
}

QJsonArray waitingToJson(const QVector<WaitingOp>& ops) {
    QJsonArray out;
    for (const WaitingOp& op : ops) {
        QJsonObject o = opBody(op);
        o["state"] = QLatin1String(stateWord(op.state));
        if (!op.error.isEmpty()) o["error"] = op.error;
        o["queuedMs"] = double(op.queuedMs);
        if (op.retried) o["retried"] = true;
        out.append(o);
    }
    return out;
}

QVector<WaitingOp> waitingFromJson(const QJsonArray& list) {
    QVector<WaitingOp> out;
    QSet<QString> seen;
    for (const QJsonValue& v : list) {
        if (out.size() >= kWaitingMax) break;
        const QJsonObject o = v.toObject();
        WaitingOp op;
        op.hostFp = o.value(QLatin1String("hostFp")).toString();
        op.hub = o.value(QLatin1String("hub")).toString();
        op.channel = o.value(QLatin1String("channel")).toString();
        op.opId = o.value(QLatin1String("opId")).toString();
        op.op = o.value(QLatin1String("op")).toString();
        op.postId = o.value(QLatin1String("postId")).toString();
        op.timeMs = timeOf(o.value(QLatin1String("time")));
        op.text = textOf(o.value(QLatin1String("text")));
        op.emoji = o.value(QLatin1String("emoji")).toString();
        op.sig = base64Of(o.value(QLatin1String("sig")), 64);
        op.error = errorWord(o.value(QLatin1String("error")));
        op.queuedMs = timeOf(o.value(QLatin1String("queuedMs")));
        op.retried = o.value(QLatin1String("retried")).toBool();
        op.thread = o.value(QLatin1String("thread")).toString();
        if (const QJsonValue target = o.value(QLatin1String("target")); target.isObject()) {
            op.targetFp = target.toObject().value(QLatin1String("fp")).toString();
            op.targetId = userIdOf(target.toObject().value(QLatin1String("userId")));
        } else if (op.op == QLatin1String("move")) {
            op.targetFp = target.toString();
        } else {
            op.targetChannel = target.toString();
        }
        op.role = o.value(QLatin1String("role")).toString();
        op.removePosts = o.value(QLatin1String("removePosts")).toBool();
        op.sub = o.value(QLatin1String("sub")).toString();
        op.name = cleanName(o.value(QLatin1String("name")).toString(), kChannelNameMax);
        op.type = o.value(QLatin1String("type")).toString();
        op.position = static_cast<int>(boundedInt(o.value(QLatin1String("position")), 0, 10000, -1));
        const auto files = parseFiles(o.value(QLatin1String("files")));
        if (!files) continue;
        op.files = *files;
        const QString state = o.value(QLatin1String("state")).toString();
        op.state = state == QLatin1String("queued") ? WaitingOp::State::Queued
                 : state == QLatin1String("expired") ? WaitingOp::State::Expired
                 : state == QLatin1String("refused") ? WaitingOp::State::Refused : WaitingOp::State::Sending;
        if (!isHostFp(op.hostFp) || !model::ids::isHexId(op.hub) || !model::ids::isHexId(op.channel) || !model::ids::isHexId(op.opId) || !isOp(op.op)
            || !model::ids::isHexId(op.postId) || op.sig.size() != 64 || seen.contains(op.opId))
            continue;
        if ((op.op == QLatin1String("react") || op.op == QLatin1String("unreact")) && !isEmoji(op.emoji)) continue;
        if (!waitingShapeOk(op)) continue;
        seen.insert(op.opId);
        out.append(op);
    }
    return out;
}

QJsonObject readsToJson(const QHash<QString, qint64>& reads) {
    QJsonObject out;
    for (auto it = reads.constBegin(); it != reads.constEnd(); ++it) out.insert(it.key(), double(it.value()));
    return out;
}

QHash<QString, qint64> readsFromJson(const QJsonObject& obj) {
    QHash<QString, qint64> out;
    for (auto it = obj.constBegin(); it != obj.constEnd() && out.size() < kReadsMax; ++it) {
        const QStringList parts = it.key().split(QLatin1Char('/'));
        if (parts.size() != 3 || !isHostFp(parts[0]) || !model::ids::isHexId(parts[1]) || !model::ids::isHexId(parts[2])) continue;
        const qint64 seq = boundedInt(it.value(), 0, (1LL << 53), -1);
        if (seq >= 0) out.insert(it.key(), seq);
    }
    return out;
}

// --- Moves (protocol 68) -------------------------------------------------------------------------------------

std::optional<QVector<FormerHost>> parseHosts(const QJsonValue& value) {
    QVector<FormerHost> out;
    if (value.isUndefined() || value.isNull()) return out;
    if (!value.isArray()) return std::nullopt;
    const QJsonArray list = value.toArray();
    if (list.size() > kFormerHostsMax) return std::nullopt;
    for (const QJsonValue& v : list) {
        const QJsonObject o = v.toObject();
        FormerHost h;
        h.fp = o.value(QLatin1String("fp")).toString();
        h.key = base64Of(o.value(QLatin1String("key")), 32);
        h.next = o.value(QLatin1String("next")).toString();
        h.time = timeOf(o.value(QLatin1String("time")));
        h.sig = base64Of(o.value(QLatin1String("sig")), 64);
        if (!isFingerprint(h.fp) || h.key.size() != 32 || !isFingerprint(h.next) || h.time <= 0 || h.sig.size() != 64) return std::nullopt;
        out.append(h);
    }
    return out;
}

std::optional<QHash<QString, QByteArray>> verifyHostChain(const QString& hub, const QVector<FormerHost>& hosts, const QByteArray& currentKey) {
    if (!model::ids::isHexId(hub) || currentKey.size() != 32 || hosts.size() > kFormerHostsMax) return std::nullopt;
    QHash<QString, QByteArray> out;
    for (int i = 0; i < hosts.size(); ++i) {
        const FormerHost& h = hosts[i];
        const QByteArray& nextKey = i + 1 < hosts.size() ? hosts[i + 1].key : currentKey;

        // Each link: the key its fingerprint names, handing the hub to the next one's key (never to itself), signed by it.
        if (h.key.size() != 32 || nextKey.size() != 32 || h.key == nextKey) return std::nullopt;
        if (synapsys::network::peer::fingerprintOf(h.key) != h.fp || synapsys::network::peer::fingerprintOf(nextKey) != h.next)
            return std::nullopt;
        const QByteArray msg = synapsys::network::hubMovedMessage(h.key, hub.toLatin1(), nextKey, h.time);
        if (h.sig.size() != int(crypto_sign_BYTES)
            || crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(h.sig.constData()),
                                           reinterpret_cast<const unsigned char*>(msg.constData()), static_cast<unsigned long long>(msg.size()),
                                           reinterpret_cast<const unsigned char*>(h.key.constData())) != 0)
            return std::nullopt;
        out.insert(h.fp, h.key);
    }
    return out;
}

// --- Files (protocol 66) -------------------------------------------------------------------------------------

bool isBlobHash(const QString& hash) { return model::ids::isLowerHex(hash, 64); }

QString blobHash(const QByteArray& blob) {
    unsigned char out[32];
    crypto_generichash(out, sizeof(out), reinterpret_cast<const unsigned char*>(blob.constData()), static_cast<unsigned long long>(blob.size()),
                       nullptr, 0);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

QString hostFileId(const QString& hostFp, const QString& homeFp, const QString& attachmentId) {
    if (!model::ids::isHexId(attachmentId)) return {};
    if (hostFp.isEmpty()) return attachmentId;
    return synapsys::network::peer::parkedFileId(homeFp, attachmentId);
}

QString localFileId(const QString& hubKey, const QString& id, const QString& hash) {
    static const QByteArray domain("SynapSYS/hub/file/local/v1");
    const QByteArray what = domain + '\0' + hubKey.toUtf8() + '\0' + id.toLatin1() + ':' + hash.toLatin1();
    unsigned char out[16];
    crypto_generichash(out, sizeof(out), reinterpret_cast<const unsigned char*>(what.constData()), static_cast<unsigned long long>(what.size()),
                       nullptr, 0);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
}

QString viewText(const QString& hubKey, const QString& text, const QVector<FileRef>& files) {
    // Only the files the post signed are ever named: anything else is zeros, which no fetch asks for.
    return synapsys::utils::MessageMarkup::rewriteAttachmentIds(text, [&](const QString& id) {
        for (const FileRef& f : files)
            if (f.id == id) return localFileId(hubKey, f.id, f.hash);
        return QString();
    });
}

// --- Mentions in posts ------------------------------------------------------------------------------

QString personToken(const QString& wireFp, const QString& userId) {
    if (!isFingerprint(wireFp) || !model::ids::isUserId(userId)) return {};
    return QStringLiteral("<@hub:") + wireFp + QLatin1Char('/') + userId + QLatin1Char('>');
}

QString channelToken(const QString& channelId) {
    if (!model::ids::isHexId(channelId)) return {};
    return QStringLiteral("<#hub:") + channelId + QLatin1Char('>');
}

namespace {
    /** @brief Turns "<mark>name" into its token, the longest names first (MessageMarkup::encodeRoleMentions' way). */
    QString encodeNames(const QString& text, QChar mark, QVector<QPair<QString, QString>> names) {
        std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        const auto isNameChar = [](QChar c) { return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-') || c == QLatin1Char('.'); };
        QString out;
        int last = 0;
        for (int pos = text.indexOf(mark); pos >= 0; pos = text.indexOf(mark, pos + 1)) {
            // Not inside a word, an address, an entity or a token ("<@", "<#", "&#39;").
            if (pos > 0 && (isNameChar(text[pos - 1]) || text[pos - 1] == QLatin1Char('<') || text[pos - 1] == QLatin1Char('&')
                            || text[pos - 1] == QLatin1Char('@') || text[pos - 1] == QLatin1Char('#')))
                continue;
            for (const auto& [name, token] : std::as_const(names)) {
                if (name.isEmpty() || token.isEmpty()) continue;
                if (text.mid(pos + 1, name.size()).compare(name, Qt::CaseInsensitive) != 0) continue;
                const int end = pos + 1 + int(name.size());
                // A longer name or address goes on: "@ada" is not "@ada@basalt".
                if (end < text.size() && (isNameChar(text[end]) || text[end] == QLatin1Char('@'))) continue;
                out += text.mid(last, pos - last) + token;
                last = end;
                pos = end - 1;
                break;
            }
        }
        return out + text.mid(last);
    }
}

QString encodeMentions(const QString& typed, const QVector<QPair<QString, QString>>& people,
                       const QVector<QPair<QString, QString>>& channels) {
    // Channels first: a channel's name may hold an '@', a person's never a '#'.
    return encodeNames(encodeNames(typed, QLatin1Char('#'), channels), QLatin1Char('@'), people);
}

QString mapMentions(const QString& text, const std::function<QString(const QString&, const QString&)>& person,
                    const std::function<QString(const QString&)>& channel) {
    static const QRegularExpression token(QStringLiteral("<@hub:([0-9a-f]{64})/([1-9][0-9]{0,19})>|<#hub:([0-9a-f]{32})>"));
    if (!text.contains(QLatin1String("hub:"))) return text;
    QString out;
    int last = 0;
    for (auto it = token.globalMatch(text); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        QString shown;
        if (m.capturedLength(3) > 0) {
            if (!channel) continue;
            shown = channel(m.captured(3));
        } else {
            if (!person || !model::ids::isUserId(m.captured(2))) continue;
            shown = person(m.captured(1), m.captured(2));
        }
        out += text.mid(last, m.capturedStart(0) - last) + shown;
        last = m.capturedEnd(0);
    }
    return out + text.mid(last);
}

// --- Search (protocol 66) ------------------------------------------------------------------------------------

QJsonObject searchBody(const QString& hostFp, const QString& hub, const SearchRequest& r, int offset) {
    if (!isHostFp(hostFp) || !model::ids::isHexId(hub) || !r.valid() || offset < 0) return {};
    QJsonObject body{ { "hostFp", hostFp }, { "hub", hub }, { "offset", offset }, { "limit", kSearchPage } };
    const QString words = r.text.trimmed();
    if (!words.isEmpty()) body["text"] = words.left(kSearchTextMax);
    if (model::ids::isHexId(r.channel)) body["channel"] = r.channel;
    if (isFingerprint(r.authorFp) && model::ids::isUserId(r.authorId)) body["author"] = QJsonObject{ { "fp", r.authorFp }, { "userId", r.authorId } };
    if (r.has == QLatin1String("file") || r.has == QLatin1String("image") || r.has == QLatin1String("link")) body["has"] = r.has;
    if (r.before > 0) body["before"] = double(r.before);
    if (r.after > 0) body["after"] = double(r.after);
    if (!body.contains(QLatin1String("text")) && !body.contains(QLatin1String("author")) && !body.contains(QLatin1String("has"))) return {};
    return body;
}

SearchPage parseSearch(const QJsonObject& obj, const QString& askedChannel) {
    SearchPage page;
    page.offset = countOf(obj.value(QLatin1String("offset")), 1000000);
    page.total = countOf(obj.value(QLatin1String("total")), 10000000);
    page.more = obj.value(QLatin1String("more")).toBool();
    QSet<QString> seen;
    int taken = 0;
    for (const QJsonValue& v : obj.value(QLatin1String("posts")).toArray()) {
        if (++taken > kSearchPage) break;
        const QJsonObject o = v.toObject();
        auto p = parsePost(o);
        if (!p || p->deleted || p->removed || seen.contains(p->postId)) continue;
        QString channel = o.value(QLatin1String("channel")).toString();
        if (channel.isEmpty()) channel = askedChannel;
        if (!model::ids::isHexId(channel)) continue;
        seen.insert(p->postId);
        page.found.append({ *p, channel });
    }
    page.taken = std::min(int(obj.value(QLatin1String("posts")).toArray().size()), kSearchPage);
    page.total = std::max(page.total, page.offset + int(page.found.size()));
    taken = 0;
    for (const QJsonValue& v : obj.value(QLatin1String("cards")).toArray()) {
        if (++taken > kSearchPage * 4) break;
        if (auto c = parseCard(v.toObject())) page.cards.append(*c);
    }
    return page;
}


// --- Calls (protocol 67) ------------------------------------------------------------------------------------

std::optional<CallMember> parseCallMember(const QJsonObject& obj) {
    CallMember m;
    m.fp = obj.value(QLatin1String("fp")).toString();
    m.userId = userIdOf(obj.value(QLatin1String("userId")));
    if (!isFingerprint(m.fp) || m.userId.isEmpty()) return std::nullopt;
    m.muted = obj.value(QLatin1String("muted")).toBool();
    m.deafened = obj.value(QLatin1String("deafened")).toBool();
    m.serverMuted = obj.value(QLatin1String("serverMuted")).toBool();
    m.voice = obj.value(QLatin1String("voice")).toBool(true);
    m.screen = obj.value(QLatin1String("screen")).toBool();
    m.camera = obj.value(QLatin1String("camera")).toBool();
    m.title = cleanName(obj.value(QLatin1String("title")).toString(), kCallTitleMax);
    m.liveSince = m.live() ? timeOf(obj.value(QLatin1String("liveSince"))) : 0;

    // Watching the one screen shared in a voice channel; never one's own.
    m.watching = obj.value(QLatin1String("watching")).toBool() && !m.screen;
    return m;
}

QVector<CallMember> parseCallMembers(const QJsonArray& list) {
    QVector<CallMember> out;
    QSet<QString> seen;
    for (const QJsonValue& v : list) {
        if (out.size() >= kCallMembersMax) break;
        const auto m = parseCallMember(v.toObject());
        if (!m || seen.contains(m->key())) continue;
        seen.insert(m->key());
        out.append(*m);
    }
    return out;
}

QHash<QString, QVector<CallMember>> parseCallList(const QJsonArray& calls) {
    QHash<QString, QVector<CallMember>> out;
    for (const QJsonValue& v : calls) {
        if (out.size() >= kChannelsMax) break;
        const QJsonObject o = v.toObject();
        const QString channel = o.value(QLatin1String("channel")).toString();
        if (!model::ids::isHexId(channel) || out.contains(channel)) continue;
        const QVector<CallMember> members = parseCallMembers(o.value(QLatin1String("members")).toArray());
        if (!members.isEmpty()) out.insert(channel, members);
    }
    return out;
}

std::optional<QByteArray> openCallKey(const QByteArray& sealed, const QByteArray& signPub, const QByteArray& signPriv) {
    if (sealed.size() != kSealedCallKeyBytes || signPub.size() != crypto_sign_PUBLICKEYBYTES || signPriv.size() != crypto_sign_SECRETKEYBYTES)
        return std::nullopt;

    // The card's Ed25519 key in its X25519 form, the host sealed to that.
    unsigned char pk[crypto_box_PUBLICKEYBYTES];
    unsigned char sk[crypto_box_SECRETKEYBYTES];
    if (crypto_sign_ed25519_pk_to_curve25519(pk, reinterpret_cast<const unsigned char*>(signPub.constData())) != 0) return std::nullopt;
    if (crypto_sign_ed25519_sk_to_curve25519(sk, reinterpret_cast<const unsigned char*>(signPriv.constData())) != 0) {
        sodium_memzero(sk, sizeof(sk));
        return std::nullopt;
    }

    QByteArray key(kCallKeyBytes, Qt::Uninitialized);
    const int opened = crypto_box_seal_open(reinterpret_cast<unsigned char*>(key.data()), reinterpret_cast<const unsigned char*>(sealed.constData()),
                                            static_cast<unsigned long long>(sealed.size()), pk, sk);
    sodium_memzero(sk, sizeof(sk));
    if (opened != 0) {
        sodium_memzero(key.data(), static_cast<size_t>(key.size()));
        return std::nullopt;
    }
    return key;
}

bool verifyCallKey(const QByteArray& hostKey, const QString& hub, const QString& channel, const QString& callId, int keyIndex,
                   const QByteArray& sealed, const QByteArray& keySig) {
    if (hostKey.size() != crypto_sign_PUBLICKEYBYTES || keySig.size() != crypto_sign_BYTES || sealed.isEmpty()) return false;
    if (!model::ids::isHexId(hub) || !model::ids::isHexId(channel) || !model::ids::isHexId(callId) || keyIndex < 0 || keyIndex >= kCallKeyRing) return false;
    const QByteArray message = network::hubCallKeyMessage(hostKey, hub.toLatin1(), channel.toLatin1(), callId.toLatin1(),
                                                          static_cast<quint32>(keyIndex), payloadHash(sealed));
    return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(keySig.constData()),
                                       reinterpret_cast<const unsigned char*>(message.constData()),
                                       static_cast<unsigned long long>(message.size()),
                                       reinterpret_cast<const unsigned char*>(hostKey.constData())) == 0;
}

quint64 callNumber(const QString& fp, const QString& userId, const QString& ownFp, const QByteArray& serverKey) {
    if (!model::ids::isUserId(userId)) return 0;
    if (fp.isEmpty() || fp == ownFp) return userId.toULongLong();
    if (serverKey.size() != 32) return 0;
    return network::peer::numericId(network::peer::remoteKey(network::peer::tagOfServerKey(serverKey), userId));
}

CallWay callWayOf(const QJsonObject& ticket) {
    const bool direct = ticket.contains(QLatin1String("url")) || ticket.contains(QLatin1String("token"));
    const bool tunnel = ticket.value(QLatin1String("tunnel")).toBool() || ticket.contains(QLatin1String("relay"));
    if (direct == tunnel) return CallWay::None;
    if (tunnel) return ticket.value(QLatin1String("tunnel")).toBool() && ticket.value(QLatin1String("relay")).isObject() ? CallWay::Tunnel : CallWay::None;
    return ticket.value(QLatin1String("url")).isString() && ticket.value(QLatin1String("token")).isString() ? CallWay::Direct : CallWay::None;
}

QString callIdOf(const QJsonObject& ticket) {
    const QString id = ticket.value(QLatin1String("callId")).toString();
    return model::ids::isHexId(id) ? id : QString();
}

}
