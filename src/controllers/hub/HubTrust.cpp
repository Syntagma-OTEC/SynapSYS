/**
 * @file HubTrust.cpp
 * @brief Every client-side check of what a hub shows: cards, posts, edits, and the signature on this account's acts.
 * @author SashexSRB
 */
#include "HubTrust.h"

#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/plexus/PlexusPeople.h"
#include "src/controllers/hub/HubController.h"
#include "src/store/BlockedUsers.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/content/MessageMarkup.h"

#include <QCoreApplication>

#include <algorithm>

namespace synapsys::controller {

using namespace hubwire;

HubTrust::HubTrust(const HubController& hubs) : hubs_(hubs) {}

void HubTrust::forget() {
    cardOk_.clear();
    verdicts_.clear();
}

QString HubTrust::addressOf(const QString& key, const QString& fp, const QString& userId) const {
    const Card* c = hubs_.card(key, fp, userId);
    const QString name = c ? c->username : QLatin1Char('#') + userId;
    return name + QLatin1Char('@') + hubs_.serverName(key, fp);
}

bool HubTrust::blocked(const QString& key, const QString& fp, const QString& userId) const {
    const auto& blocks = network::BlockedUsers::instance();
    if (blocks.isEmpty() || hubs_.isSelf(fp, userId)) return false;
    const QString blockKey = fp.isEmpty() ? userId
                           : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_.serverKeyOf(key, fp)), userId);
    return blocks.isBlocked(blockKey);
}

QString HubTrust::quietLine(const QString& key, const QString& fp, const QString& userId) const {
    return QCoreApplication::translate("HubTrust", "label.hubQuietRow").arg(addressOf(key, fp, userId));
}

QString HubTrust::excerpt(const QString& key, const Post& post, Check check) const {
    if (check != Check::Valid) return quietLine(key, post.authorFp, post.authorId);
    // Mentions by name; another server's tokens as words.
    QString words = hubs_.plainMentions(key, plexuspeople::neutralizeRemote(utils::MessageMarkup::body(post.shownText()),
                                                                     DmMessageController::neutralWords())).left(400);
    words.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return words.simplified();
}

ServerKey HubTrust::authorKey(const QString& key, const QString& fp) const {
    const auto linked = [](const QString& serverFp) {
        const auto s = network::PlexusPeersStore::instance().byFingerprint(serverFp);
        return s && s->linked ? s->key : QByteArray();
    };
    const HubController::MembersState& state = hubs_.members(key);
    const auto& serverKey = hubs_.identity().serverKey;
    const ServerKey found = keyForServer(fp, hubs_.ownFingerprint(), serverKey ? serverKey() : QByteArray(), linked,
                                         state.servers);
    if (found.source != KeySource::Unknown) return found;

    // A server that left the hub is in no list any more: the key its members' cards carry stands in (held to the
    // fingerprint when it was taken).
    const auto kept = state.leftKeys.constFind(fp);
    return kept != state.leftKeys.constEnd() ? ServerKey{ *kept, KeySource::ViaHost } : ServerKey{};
}

bool HubTrust::cardOk(const QString& key, const Card& c) const {
    const QString cacheKey = key + QLatin1Char('|') + c.key() + QLatin1Char('|') + QString::fromLatin1(c.signPub.toHex())
                           + QLatin1Char('|') + QString::number(c.issuedAt) + QLatin1Char('|') + c.host;
    if (const auto it = cardOk_.constFind(cacheKey); it != cardOk_.constEnd()) return *it;
    const Hub* h = hubs_.hub(key);
    // Under the host key it was issued for (protocol 68: a former host's, vouched for by the chain).
    bool okay = h && cardVerifies(authorKey(key, c.fp), hubs_.hostKeys(key).of(c.host), h->hub, c);

    // This server's own people in a hub hosted elsewhere: the card says what this client knows of them, or it is
    // refused (finding 2: the host could swap in a card from an old join).
    if (okay && h && !h->hostFp.isEmpty() && c.fp.isEmpty() && hubs_.identity().localMember)
        if (const auto known = hubs_.identity().localMember(c.userId))
            okay = known->first == c.username && (known->second.isEmpty() || known->second == c.displayName);
    if (cardOk_.size() > 20000) cardOk_.clear();
    cardOk_.insert(cacheKey, okay);
    return okay;
}

Verdict HubTrust::verify(const QString& key, const QString& channelId, const Post& post) const {
    const Hub* h = hubs_.hub(key);
    if (!h) return {};

    // The signing keys of the author's cards that verify (each card checked once: cardOk_ keeps the answer).
    QVector<QByteArray> keys;
    const QVector<Card> held = hubs_.members(key).cards.value(memberKey(post.authorFp, post.authorId));
    for (const Card& c : held)
        if (cardOk(key, c)) keys.append(c.signPub);
    if (keys.isEmpty()) {
        // None that verifies: none held at all, or the held ones fail.
        Verdict v;
        v.check = held.isEmpty() ? Check::NoCard : authorKey(key, post.authorFp).source == KeySource::Unknown ? Check::NoKey : Check::BadCard;
        return v;
    }
    std::sort(keys.begin(), keys.end());

    // The same post against the same keys has the same verdict (review E-M1): it is worked out once. The key holds
    // everything the verdict depends on, so a card, server key or chain that changes asks again by itself.
    const HostKeys hosts = hubs_.hostKeys(key);
    const ServerKey author = authorKey(key, post.authorFp);
    const QByteArray cacheKey = verdictKey(post, hosts, h->hub, channelId, keys, author);
    if (const auto known = verdicts_.constFind(cacheKey); known != verdicts_.constEnd()) return *known;
    const Verdict v = verifyPostKeys(post, hosts, h->hub, channelId, keys, author);
    if (verdicts_.size() >= kVerdictsKept) verdicts_.clear();
    verdicts_.insert(cacheKey, v);
    return v;
}

void HubTrust::stripForgedEdit(Post& post, const Verdict& verdict) {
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

bool HubTrust::sign(WaitingOp& op) const {
    const Hub* h = hubs_.hub(op.hubKey());
    const auto& id = hubs_.identity();
    if (!h || !id.signPrivateKey || !id.serverKey || !id.userId) return false;
    // Never for no host key (a Retry after a move to a host whose key is not known yet): that act could verify nowhere.
    if (hubs_.hostKey(*h).size() != 32) return false;
    const Act a{ hubs_.hostKey(*h), op.hub, op.channel, id.serverKey(), id.userId(), op.op, op.postId, op.timeMs,
                 payloadFor(op) };
    op.sig = signAct(id.signPrivateKey(), a);
    return op.sig.size() == 64;
}

}
