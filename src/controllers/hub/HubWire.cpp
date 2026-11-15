/**
 * @file HubWire.cpp
 * @brief Implementation of HubWire.h.
 * @author SashexSRB
 */

#include "HubWire.h"

#include "src/model/Expressions.h"
#include "src/network/SecureProtocol.h"
#include "src/utils/TextSanitize.h"

#include <QSet>

#include <sodium.h>

#include <cmath>

namespace synapsys::controller::hubwire {

namespace {
    bool isLowerHex(const QString& text, int length) {
        if (text.size() != length) return false;
        for (const QChar c : text) {
            const char16_t u = c.unicode();
            if (!((u >= u'0' && u <= u'9') || (u >= u'a' && u <= u'f'))) return false;
        }
        return true;
    }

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

    /** @return A post's text from a frame: controls other than line breaks gone, at most kTextMax code points. */
    QString textOf(const QJsonValue& v) {
        if (!v.isString()) return {};
        const QString s = v.toString();
        if (s.size() > kTextMax * 4) return {};   // nothing sane is that long; never worked through
        return s;
    }

    /** @return An avatar or icon hash: 64 lower-case hex digits, or empty. */
    QString hashOf(const QJsonValue& v) {
        const QString s = v.toString();
        return isLowerHex(s, 64) ? s : QString();
    }

    const char* const kOps[] = { "post", "edit", "delete", "react", "unreact" };

    bool isOp(const QString& op) {
        for (const char* known : kOps)
            if (op == QLatin1String(known)) return true;
        return false;
    }
}

// --- Shapes ------------------------------------------------------------------------------------------------

bool isHexId(const QString& id) { return isLowerHex(id, 32); }

bool isFingerprint(const QString& fp) { return isLowerHex(fp, 64); }

bool isUserId(const QString& id) {
    if (id.isEmpty() || id.size() > 20 || id.at(0) == QLatin1Char('0')) return false;
    for (const QChar c : id)
        if (c < QLatin1Char('0') || c > QLatin1Char('9')) return false;
    bool ok = false;
    id.toULongLong(&ok);
    return ok;
}

QString userIdOf(const QJsonValue& value) {
    if (value.isString()) return isUserId(value.toString()) ? value.toString() : QString();
    const qint64 n = boundedInt(value, 1, (1LL << 53));
    return n > 0 ? QString::number(n) : QString();
}

QString cleanName(const QString& text, int max) {
    return synapsys::text::displayName(text.left(max * 4), max);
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

QString errorWord(const QJsonValue& value) {
    const QString s = value.toString();
    if (s.isEmpty() || s.size() > 32) return {};
    for (const QChar c : s)
        if (!((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('_')))
            return {};
    return s;
}

// --- What the server says ----------------------------------------------------------------------------------

std::optional<Channel> parseChannel(const QJsonObject& obj) {
    Channel c;
    c.id = obj.value(QLatin1String("id")).toString();
    if (!isHexId(c.id)) return std::nullopt;
    c.name = cleanName(obj.value(QLatin1String("name")).toString(), kChannelNameMax);
    if (c.name.isEmpty()) return std::nullopt;
    const QString type = obj.value(QLatin1String("type")).toString();
    if (type != QLatin1String("text") && type != QLatin1String("announcement")) return std::nullopt;
    c.announcement = type == QLatin1String("announcement");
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
    if (!isHostFp(h.hostFp) || !isHexId(h.hub)) return std::nullopt;
    h.hostAlias = cleanName(obj.value(QLatin1String("hostAlias")).toString(), kNameMax);
    h.name = cleanName(obj.value(QLatin1String("name")).toString(), kNameMax);
    if (h.name.isEmpty()) return std::nullopt;
    h.description = synapsys::text::withoutControlsKeepingLines(obj.value(QLatin1String("description")).toString().left(kDescriptionMax * 4),
                                                                kDescriptionMax);
    h.servers = countOf(obj.value(QLatin1String("servers")), kServersMax * 4);
    h.members = countOf(obj.value(QLatin1String("members")), kMembersMax * 4);
    h.channelCount = static_cast<int>(boundedInt(obj.value(QLatin1String("channelCount")), 0, kChannelsMax, -1));
    h.joined = obj.value(QLatin1String("joined")).toBool();
    h.joining = !h.joined && obj.value(QLatin1String("joining")).toBool();
    h.mayJoin = obj.value(QLatin1String("mayJoin")).toBool(true);
    h.up = h.hostFp.isEmpty() || obj.value(QLatin1String("up")).toBool(true);
    h.since = timeOf(obj.value(QLatin1String("since")));
    if (h.joined) h.channels = parseChannels(obj.value(QLatin1String("channels")).toArray());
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
    if (p.seq <= 0 || !isHexId(p.postId)) return std::nullopt;
    const QJsonObject author = obj.value(QLatin1String("author")).toObject();
    p.authorFp = author.value(QLatin1String("fp")).toString();
    p.authorId = userIdOf(author.value(QLatin1String("userId")));
    if (!isHostFp(p.authorFp) || p.authorId.isEmpty()) return std::nullopt;

    // A deleted post keeps seq, postId, author and its signed delete, nothing else.
    if (obj.contains(QLatin1String("del"))) {
        const QJsonObject del = obj.value(QLatin1String("del")).toObject();
        p.deleted = true;
        p.delTime = timeOf(del.value(QLatin1String("time")));
        p.delSig = base64Of(del.value(QLatin1String("sig")), 64);
        if (p.delSig.size() != 64) return std::nullopt;
        return p;
    }

    p.time = timeOf(obj.value(QLatin1String("time")));
    p.stored = timeOf(obj.value(QLatin1String("stored")));
    p.text = textOf(obj.value(QLatin1String("text")));
    p.sig = base64Of(obj.value(QLatin1String("sig")), 64);
    if (p.sig.size() != 64) return std::nullopt;
    if (obj.contains(QLatin1String("edit"))) {
        const QJsonObject edit = obj.value(QLatin1String("edit")).toObject();
        p.edited = true;
        p.editTime = timeOf(edit.value(QLatin1String("time")));
        p.editText = textOf(edit.value(QLatin1String("text")));
        p.editSig = base64Of(edit.value(QLatin1String("sig")), 64);
        if (p.editSig.size() != 64) return std::nullopt;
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
    if (!c.avatarHash.isEmpty() && !isLowerHex(c.avatarHash, 64)) return std::nullopt;
    c.signPub = base64Of(obj.value(QLatin1String("signPub")), 32);
    c.issuedAt = timeOf(obj.value(QLatin1String("issuedAt")));
    c.cardSig = base64Of(obj.value(QLatin1String("cardSig")), 64);
    if (c.signPub.size() != 32 || c.cardSig.size() != 64) return std::nullopt;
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
        if (isFingerprint(i.hostFp) && isHexId(i.hub) && !i.name.isEmpty()) a.invites.append(i);
    }
    for (const QJsonValue& v : obj.value(QLatin1String("taking")).toArray()) {
        if (a.taking.size() >= kHubsMax) break;
        const QJsonObject o = v.toObject();
        Admin::Taking t{ o.value(QLatin1String("hostFp")).toString(), cleanName(o.value(QLatin1String("hostAlias")).toString(), kNameMax),
                         o.value(QLatin1String("hub")).toString(), cleanName(o.value(QLatin1String("name")).toString(), kNameMax),
                         countOf(o.value(QLatin1String("servers")), kServersMax * 4),
                         countOf(o.value(QLatin1String("localMembers")), kMembersMax * 4),
                         o.value(QLatin1String("mayJoin")).toBool(true), o.value(QLatin1String("up")).toBool(true) };
        if (isFingerprint(t.hostFp) && isHexId(t.hub) && !t.name.isEmpty()) a.taking.append(t);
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
        if (isHexId(h.hub) && !h.name.isEmpty()) a.hosted.append(h);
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

QByteArray actMessage(const Act& act) {
    if (act.hostKey.size() != 32 || act.authorServerKey.size() != 32 || !isHexId(act.hub) || !isHexId(act.channel)
        || !isHexId(act.postId) || !isUserId(act.authorUserId) || !isOp(act.op) || act.timeMs < 0)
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
    if (serverKey.size() != 32 || hostKey.size() != 32 || !isHexId(hub) || !isUserId(card.userId) || card.signPub.size() != 32
        || card.cardSig.size() != 64)
        return false;
    const QByteArray msg = synapsys::network::hubMemberMessage(hostKey, hub.toLatin1(), serverKey, card.userId.toULongLong(),
                                                               card.username.toUtf8(), card.displayName.toUtf8(),
                                                               card.avatarHash.toLatin1(), card.signPub, card.issuedAt);
    return crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(card.cardSig.constData()),
                                       reinterpret_cast<const unsigned char*>(msg.constData()), static_cast<unsigned long long>(msg.size()),
                                       reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0;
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
        unsigned char hash[32];
        crypto_generichash(hash, sizeof(hash), reinterpret_cast<const unsigned char*>(s.serverKey.constData()), 32, nullptr, 0);
        if (QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(hash), 32).toHex()) != fp) return {};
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

    act.op = QStringLiteral("post");
    act.timeMs = post.time;
    act.payload = post.text.toUtf8();
    if (!verifyAct(card->signPub, act, post.sig)) return Check::BadSignature;
    if (!post.edited) return Check::Valid;

    act.op = QStringLiteral("edit");
    act.timeMs = post.editTime;
    act.payload = post.editText.toUtf8();
    return verifyAct(card->signPub, act, post.editSig) ? Check::Valid : Check::BadSignature;
}

Verdict verifyPost(const Post& post, const QByteArray& hostKey, const QString& hub, const QString& channel,
                   const QVector<Card>& cards, const ServerKey& authorKey) {
    Verdict v;
    if (cards.isEmpty()) return v;
    if (authorKey.source == KeySource::Unknown || authorKey.key.size() != 32) {
        v.check = Check::NoKey;
        return v;
    }

    // The author's cards that verify: their signing keys are the ones that may sign for them.
    QVector<QByteArray> keys;
    for (const Card& c : cards)
        if (c.fp == post.authorFp && c.userId == post.authorId && verifyCard(authorKey.key, hostKey, hub, c)) keys.append(c.signPub);
    if (keys.isEmpty()) {
        v.check = Check::BadCard;
        return v;
    }
    const auto anyKey = [&](const Act& act, const QByteArray& sig) {
        for (const QByteArray& k : keys)
            if (verifyAct(k, act, sig)) return true;
        return false;
    };

    Act act{ hostKey, hub, channel, authorKey.key, post.authorId, QString(), post.postId, 0, QByteArray() };
    if (post.deleted) {
        act.op = QStringLiteral("delete");
        act.timeMs = post.delTime;
        v.deleteValid = anyKey(act, post.delSig);
        v.check = v.deleteValid ? Check::Valid : Check::BadSignature;
        return v;
    }
    act.op = QStringLiteral("post");
    act.timeMs = post.time;
    act.payload = post.text.toUtf8();
    v.check = anyKey(act, post.sig) ? Check::Valid : Check::BadSignature;
    if (post.edited) {
        act.op = QStringLiteral("edit");
        act.timeMs = post.editTime;
        act.payload = post.editText.toUtf8();
        v.editValid = anyKey(act, post.editSig);
    }
    return v;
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
        } else {
            shown.edited = false;
            shown.editTime = 0;
            shown.editText.clear();
            shown.editSig.clear();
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
    if (op.op == QLatin1String("post") || op.op == QLatin1String("edit")) body["text"] = op.text;
    if (op.op == QLatin1String("react") || op.op == QLatin1String("unreact")) body["emoji"] = op.emoji;
    return body;
}

namespace {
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
        const QString state = o.value(QLatin1String("state")).toString();
        op.state = state == QLatin1String("queued") ? WaitingOp::State::Queued
                 : state == QLatin1String("expired") ? WaitingOp::State::Expired
                 : state == QLatin1String("refused") ? WaitingOp::State::Refused : WaitingOp::State::Sending;
        if (!isHostFp(op.hostFp) || !isHexId(op.hub) || !isHexId(op.channel) || !isHexId(op.opId) || !isOp(op.op)
            || !isHexId(op.postId) || op.sig.size() != 64 || seen.contains(op.opId))
            continue;
        if ((op.op == QLatin1String("react") || op.op == QLatin1String("unreact")) && !isEmoji(op.emoji)) continue;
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
        if (parts.size() != 3 || !isHostFp(parts[0]) || !isHexId(parts[1]) || !isHexId(parts[2])) continue;
        const qint64 seq = boundedInt(it.value(), 0, (1LL << 53), -1);
        if (seq >= 0) out.insert(it.key(), seq);
    }
    return out;
}

}
