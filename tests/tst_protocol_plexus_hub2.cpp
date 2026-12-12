/**
 * @file tst_protocol_plexus_hub2.cpp
 * @brief Plexus Hub roles, moderation, pins and threads between real servers (17g-6a, protocol 65).
 *
 * One part of the protocol tests, against three servers of its own, set up as
 * tst_protocol_plexus_hub's are: A (the part's server, the host) and B and C,
 * which take part. A is linked with B ("kestrel" on A, "syntagma" on B) and
 * with C ("basalt" on A, "syntagma" on C); B and C are not linked with each
 * other. Two peers the test plays itself (support/PlexusFixture.h) bring the
 * members a hub needs to fill its fifty role holders, and forge acts.
 *
 * What is checked: ranks (owner, admin, moderator, member) given by signed
 * role acts and by the host's operator, each rank acting only below itself;
 * a moderator's removal of a member's post seen everywhere and refused on an
 * admin's; pins newest first, a pins page, the fifty-first refused; replies in
 * threads with their own numbers, roots counting them, thread history in
 * pages, no reply to a reply, reply events carrying their root; a kick (the
 * member may join again, the replayed kick changes nothing); a ban (joins and
 * acts BANNED, removePosts), unban; channel acts by an admin of another
 * server; HUB_OUT at the member's devices; the operator reading roles and
 * members of a hub it never joined; an operator block on the host acting as a
 * ban, and on a taking-part server keeping the person out of history,
 * threads, pins and events; forged and replayed acts refused.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include <QScopeGuard>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::ownFingerprint;
using synapsys::test::FakeLinkPeer;
using synapsys::test::freshSeed;
using synapsys::test::fpOf;

namespace {
    using Account = DmSide::Account;

    QByteArray blake(const QByteArray& data) {
        QByteArray out(32, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), 32, reinterpret_cast<const unsigned char*>(data.constData()),
                           static_cast<unsigned long long>(data.size()), nullptr, 0);
        return out;
    }

    QString randomId() {
        QByteArray b(16, '\0');
        randombytes_buf(b.data(), 16);
        return QString::fromLatin1(b.toHex());
    }

    bool verified(const QByteArray& key, const QByteArray& sig, const QByteArray& message) {
        return key.size() == crypto_sign_PUBLICKEYBYTES && sig.size() == crypto_sign_BYTES
            && crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                           reinterpret_cast<const unsigned char*>(message.constData()),
                                           static_cast<unsigned long long>(message.size()),
                                           reinterpret_cast<const unsigned char*>(key.constData())) == 0;
    }

    /** @brief The bytes an act's signature binds the hash of (header, protocol 65 block). */
    QByteArray payloadOf(const QJsonObject& f) {
        const QString op = f.value("op").toString();
        const QJsonObject target = f.value("target").toObject();
        const QByteArray who = (target.value("fp").toString() + QLatin1Char(':') + target.value("userId").toString()).toUtf8();
        if (op == QLatin1String("post") || op == QLatin1String("edit")) return f.value("text").toString().toUtf8();
        if (op == QLatin1String("reply")) return f.value("thread").toString().toLatin1() + f.value("text").toString().toUtf8();
        if (op == QLatin1String("react") || op == QLatin1String("unreact")) return f.value("emoji").toString().toUtf8();
        if (op == QLatin1String("role")) return who + ':' + f.value("role").toString().toUtf8();
        if (op == QLatin1String("kick") || op == QLatin1String("unban")) return who;
        if (op == QLatin1String("ban")) return who + (f.value("removePosts").toBool() ? ":1" : ":0");
        if (op == QLatin1String("channel"))
            return (f.value("sub").toString() + QLatin1Char('\n') + f.value("target").toString() + QLatin1Char('\n') + f.value("type").toString()
                    + QLatin1Char('\n') + (f.contains("position") ? QString::number(f.value("position").toInt()) : QString()) + QLatin1Char('\n')
                    + f.value("name").toString()).toUtf8();
        return QByteArray();
    }

    bool isMemberAct(const QString& op) {
        return op == QLatin1String("role") || op == QLatin1String("kick") || op == QLatin1String("ban") || op == QLatin1String("unban")
            || op == QLatin1String("channel");
    }
}

/**
 * @class TestProtocolPlexusHub2
 * @brief A hosts, B and C take part; played peers fill the role holders and forge.
 */
class TestProtocolPlexusHub2 : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusHub2() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("400"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("MAX_HUBS_PER_SERVER"), QStringLiteral("2"));
        envOverrides_.insert(QStringLiteral("MAX_HUB_MEMBERS"), QStringLiteral("80"));
        envOverrides_.insert(QStringLiteral("MAX_HUB_SERVERS"), QStringLiteral("5"));
        envOverrides_.insert(QStringLiteral("MAX_CONNECTIONS_PER_ADDRESS"), QStringLiteral("60"));
        envOverrides_.insert(QStringLiteral("MAX_SESSIONS_PER_ACCOUNT"), QStringLiteral("12"));
        envOverrides_.insert(QStringLiteral("MAX_PRELOGIN_PER_ADDRESS"), QStringLiteral("40"));
        envOverrides_.insert(QStringLiteral("ACCEPT_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("LOGIN_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("PASSWORD_OP_RATE_LIMIT"), QStringLiteral("100000"));
    }

private:
    /** @brief One member as the test drives them: the account, its connection, and the server it lives on. */
    struct M {
        Account* a = nullptr;
        ProtocolClient* c = nullptr;
        char at = 'A';
    };

    ExtraServer b_, c_;
    bool extrasUp_ = false;
    QString extrasWhy_;

    std::unique_ptr<ProtocolClient> adminA_, adminB_, adminC_;
    QByteArray keyA_, keyB_, keyC_;
    QString hexA_, hexB_, hexC_;
    std::unique_ptr<DmSide> sideA_, sideB_, sideC_;

    Account owner_, a1_, a2_, a3_, b1_, b2_, b3_, c1_, c2_;
    ProtocolClient ownerC_, a1C_, a2C_, a3C_, b1C_, b2C_, b3C_, c1C_, c2C_;
    M owner, a1, a2, a3, b1, b2, b3, c1, c2;

    QString hub_, lobby_, news_, hub2_;
    QString a2Root_;   ///< A post of a2's in the lobby, a thread's root.

#define REQUIRE_ALL()                                                                   \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (!extrasUp_) QFAIL(qPrintable(extrasWhy_));                                  \
    } while (false)

    static QString addressOf(quint16 port) { return QStringLiteral("127.0.0.1:%1").arg(port); }
    static QString describe(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
    static QByteArray itemBody(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
    static QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }

    /**
     * @brief Every connection of the test that hub pushes reach. The owner's account is a hub member, so its operator session
     *        gets every hub event too; one left unread long enough fills its socket and the server drops it as a peer that
     *        stopped reading (SecureLayer's send-stall budget). Each request drains them all first.
     */
    static inline std::vector<ProtocolClient*> everyone_;

    static void drainAll() {
        for (ProtocolClient* c : everyone_)
            if (c->connected()) c->drain();
    }

    static Frame ask(ProtocolClient& c, Magic magic, Magic answer, const QJsonObject& body, int timeoutMs = 15000) {
        drainAll();
        Frame f;
        f.status = 255;
        if (!c.connected()) return f;
        c.send(magic, body);
        if (!c.await(answer, &f, timeoutMs)) f.status = 255;
        return f;
    }

    static bool waitUntil(const std::function<bool()>& done, int timeoutMs = 20000) {
        QElapsedTimer clock;
        clock.start();
        do {
            if (done()) return true;
            drainAll();
            QThread::msleep(250);
        } while (clock.elapsed() < timeoutMs);
        return false;
    }

    static bool awaitWhere(ProtocolClient& c, Magic magic, const std::function<bool(const QJsonObject&)>& wanted, Frame* out,
                           int timeoutMs = 15000) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < timeoutMs) {
            Frame f;
            if (!c.await(magic, &f, static_cast<int>(std::max<qint64>(100, timeoutMs - clock.elapsed())))) return false;
            if (wanted(f.payload)) {
                if (out) *out = f;
                return true;
            }
        }
        return false;
    }

    /** @brief An event of @p kind about post @p postId (any post when empty). */
    static bool sawEvent(ProtocolClient& c, const QString& kind, const QString& postId, Frame* out = nullptr, int timeoutMs = 15000) {
        return awaitWhere(c, Magic::HubEvent, [&](const QJsonObject& o) {
            return o.value("kind").toString() == kind && (postId.isEmpty() || o.value("post").toObject().value("postId").toString() == postId);
        }, out, timeoutMs);
    }

    static QJsonObject plexusPage(ProtocolClient& c) {
        c.forget();
        return ask(c, Magic::PlexusLinksFetch, Magic::PlexusLinksFetchResponse, {}).payload;
    }

    static QJsonObject linkNamed(const QJsonObject& p, const QString& alias) {
        for (const QJsonValue& v : p.value("links").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    static bool waitState(ProtocolClient& c, const QString& alias, const QString& state, int timeoutMs = 60000) {
        QJsonObject link;
        const bool ok = waitUntil([&] {
            link = linkNamed(plexusPage(c), alias);
            return link.value("state").toString() == state;
        }, timeoutMs);
        if (!ok) qWarning().noquote() << "link" << alias << "last seen as" << describe(link);
        return ok;
    }

    static Frame addLink(ProtocolClient& c, const QString& alias, const QString& address, const QString& fingerprint) {
        c.forget();
        return ask(c, Magic::PlexusLinkAdd, Magic::PlexusLinkAddResponse, { {"alias", alias}, {"address", address}, {"fingerprint", fingerprint} });
    }

    static QJsonObject adminPage(ProtocolClient& c) { return ask(c, Magic::HubAdminFetch, Magic::HubAdminFetchResponse, {}).payload; }

    static QJsonObject hostedNamed(const QJsonObject& page, const QString& hub) {
        for (const QJsonValue& v : page.value("hosted").toArray())
            if (v.toObject().value("hub").toString() == hub) return v.toObject();
        return {};
    }

    static QString serverState(const QJsonObject& hosted, const QString& fp) {
        for (const QJsonValue& v : hosted.value("servers").toArray())
            if (v.toObject().value("fp").toString() == fp) return v.toObject().value("state").toString();
        return QString();
    }

    static QJsonObject listed(ProtocolClient& c, const QString& hub) {
        for (const QJsonValue& v : ask(c, Magic::HubList, Magic::HubListResponse, {}).payload.value("hubs").toArray())
            if (v.toObject().value("hub").toString() == hub) return v.toObject();
        return {};
    }

    static QJsonObject channelObject(const QJsonObject& entry, const QString& name) {
        for (const QJsonValue& v : entry.value("channels").toArray())
            if (v.toObject().value("name").toString() == name) return v.toObject();
        return {};
    }

    static QJsonObject postWithId(const QJsonArray& posts, const QString& postId) {
        for (const QJsonValue& v : posts)
            if (v.toObject().value("postId").toString() == postId) return v.toObject();
        return {};
    }

    static QStringList idsOf(const QJsonArray& posts) {
        QStringList out;
        for (const QJsonValue& v : posts) out << v.toObject().value("postId").toString();
        return out;
    }

    // --- Members and their acts ------------------------------------------------------------------------------

    QByteArray keyOf(char at) const { return at == 'A' ? keyA_ : at == 'B' ? keyB_ : keyC_; }
    QString fpAt(char at) const { return at == 'A' ? hexA_ : at == 'B' ? hexB_ : hexC_; }
    static QString hostFpFor(const M& m, const QString& hexA) { return m.at == 'A' ? QString() : hexA; }
    QString hostFp(const M& m) const { return hostFpFor(m, hexA_); }

    /** @brief The member as an act's target names them. */
    QJsonObject target(const M& m) const { return QJsonObject{ {"fp", fpAt(m.at)}, {"userId", m.a->userId} }; }

    /**
     * @brief An act of @p m signed as their client signs it: @p f holds op and the op's fields (channel and postId for acts on
     *        posts; for acts on the hub both are set here, to the hub and the opId).
     */
    QJsonObject sign(const M& m, QJsonObject f, qint64 at = 0, const QString& hub = QString()) const {
        const QString hubId = hub.isEmpty() ? hub_ : hub;
        const QString opId = randomId();
        const QString op = f.value("op").toString();
        if (isMemberAct(op)) {
            f.insert("channel", hubId);
            f.insert("postId", opId);
        }
        const qint64 time = at > 0 ? at : QDateTime::currentMSecsSinceEpoch();
        const QByteArray message = synapsys::network::hubPostMessage(keyA_, hubId.toLatin1(), f.value("channel").toString().toLatin1(), keyOf(m.at),
                                                                     m.a->userId.toULongLong(), op.toLatin1(), f.value("postId").toString().toLatin1(),
                                                                     time, blake(payloadOf(f)));
        f.insert("hostFp", hostFp(m));
        f.insert("hub", hubId);
        f.insert("opId", opId);
        f.insert("time", static_cast<double>(time));
        f.insert("sig", b64(signWith(m.a->signPriv, message)));
        return f;
    }

    /**
     * @brief Sends an act and returns its final word: "stored" or the error (at once for a hub hosted here, by HUB_OP_STATE
     *        otherwise). One refused RATE_LIMITED by the host is signed again and sent after a second.
     */
    QString settle(const M& m, const std::function<QJsonObject()>& make, QJsonObject* sent = nullptr, Frame* state = nullptr) {
        for (int attempt = 0; attempt < 40; ++attempt) {
            const QJsonObject body = make();
            if (sent) *sent = body;
            const QString opId = body.value("opId").toString();
            const Frame f = ask(*m.c, Magic::HubOp, Magic::HubOpResponse, body);
            QString result;
            if (f.status == 255) return QStringLiteral("NO_ANSWER");
            if (f.status != 0) {
                result = f.payload.value("error").toString();
            } else if (f.payload.value("status").toString() == QLatin1String("stored")) {
                result = QStringLiteral("stored");
                if (state) *state = f;
            } else {
                Frame st;
                if (!awaitWhere(*m.c, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &st, 30000))
                    return QStringLiteral("NO_STATE");
                if (state) *state = st;
                result = st.payload.value("state").toString() == QLatin1String("stored") ? QStringLiteral("stored")
                                                                                         : st.payload.value("error").toString();
            }
            if (result != QLatin1String("RATE_LIMITED")) return result;
            QThread::msleep(1100);
        }
        return QStringLiteral("RATE_LIMITED");
    }

    QString act(const M& m, const QJsonObject& f, QJsonObject* sent = nullptr, Frame* state = nullptr) {
        return settle(m, [&] { return sign(m, f); }, sent, state);
    }

    /** @brief Sends exactly @p body again (a replay) and returns its final word. */
    QString resend(const M& m, const QJsonObject& body) {
        return settle(m, [&] { return body; });
    }

    QString post(const M& m, const QString& channel, const QString& text, QString* postId) {
        *postId = randomId();
        return act(m, { {"op", "post"}, {"channel", channel}, {"postId", *postId}, {"text", text} });
    }

    QJsonArray history(const M& m, const QString& channel, int limit = 50, qint64 before = 0, Frame* out = nullptr, const QString& thread = QString()) {
        QJsonObject req{ {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel}, {"limit", limit} };
        if (before > 0) req.insert("before", static_cast<double>(before));
        if (!thread.isEmpty()) req.insert("thread", thread);
        const Frame f = ask(*m.c, Magic::HubHistory, Magic::HubHistoryResponse, req);
        if (out) *out = f;
        return f.payload.value("posts").toArray();
    }

    Frame pins(const M& m, const QString& channel, int offset = 0) {
        return ask(*m.c, Magic::HubPins, Magic::HubPinsResponse, { {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel}, {"offset", offset} });
    }

    Frame threads(const M& m, const QString& channel, int limit = 50, qint64 before = 0) {
        QJsonObject req{ {"hostFp", hostFp(m)}, {"hub", hub_}, {"channel", channel}, {"limit", limit} };
        if (before > 0) req.insert("before", static_cast<double>(before));
        return ask(*m.c, Magic::HubThreads, Magic::HubThreadsResponse, req);
    }

    Frame roles(const M& m) { return ask(*m.c, Magic::HubRoles, Magic::HubRolesResponse, { {"hostFp", hostFp(m)}, {"hub", hub_} }); }

    Frame members(const M& m) {
        return ask(*m.c, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hostFp(m)}, {"hub", hub_}, {"offset", 0}, {"limit", 200} });
    }

    /** @return The role @p roles names for @p who, "member" when none. */
    QString roleIn(const QJsonArray& roles, const M& who) const {
        for (const QJsonValue& v : roles)
            if (v.toObject().value("fp").toString() == fpAt(who.at) && v.toObject().value("userId").toString() == who.a->userId)
                return v.toObject().value("role").toString();
        return QStringLiteral("member");
    }

    Frame adminRole(const QString& fp, const QString& userId, const QString& op, const QString& role = QString(), bool removePosts = false,
                    const QString& hub = QString()) {
        QJsonObject req{ {"hub", hub.isEmpty() ? hub_ : hub}, {"fp", fp}, {"userId", userId}, {"op", op} };
        if (!role.isEmpty()) req.insert("role", role);
        if (removePosts) req.insert("removePosts", true);
        return ask(*adminA_, Magic::HubAdminRole, Magic::HubAdminRoleResponse, req);
    }

    /** @brief Joins and waits until the member's list shows the hub joined. */
    bool joinAndWait(const M& m) {
        const Frame f = ask(*m.c, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hostFp(m)}, {"hub", hub_} });
        if (f.status != 0) {
            qWarning().noquote() << "join refused:" << describe(f.payload);
            return false;
        }
        return waitUntil([&] { return listed(*m.c, hub_).value("joined").toBool(); });
    }

    /** @brief A join the host refuses: the error, said at once (here) or pushed later (remote). */
    QString joinRefusal(const M& m) {
        m.c->forget();
        const Frame f = ask(*m.c, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hostFp(m)}, {"hub", hub_} });
        if (f.status != 0) return f.payload.value("error").toString();
        Frame late;
        if (!awaitWhere(*m.c, Magic::HubJoinResponse, [](const QJsonObject& o) { return o.contains("error"); }, &late, 20000))
            return QStringLiteral("joined: ") + f.payload.value("status").toString();
        return late.payload.value("error").toString();
    }

    /** @brief Whether the removal in @p post verifies against @p card (the moderator's) for a post of @p channel. */
    bool removalValid(const QJsonObject& post, const QJsonObject& card, const QString& channel, const QByteArray& removerServerKey) const {
        const QJsonObject removed = post.value("removed").toObject();
        const QJsonObject by = removed.value("by").toObject();
        const QByteArray message = synapsys::network::hubPostMessage(keyA_, hub_.toLatin1(), channel.toLatin1(), removerServerKey,
                                                                     by.value("userId").toString().toULongLong(), "remove",
                                                                     post.value("postId").toString().toLatin1(),
                                                                     static_cast<qint64>(removed.value("time").toDouble()), blake(QByteArray()));
        return verified(QByteArray::fromBase64(card.value("signPub").toString().toLatin1()),
                        QByteArray::fromBase64(removed.value("sig").toString().toLatin1()), message);
    }

    /** @brief Whether @p card is signed by @p serverKey for the hub on A (as a viewer's client checks it). */
    bool cardValid(const QJsonObject& card, const QByteArray& serverKey) const {
        const QByteArray message = synapsys::network::hubMemberMessage(keyA_, hub_.toLatin1(), serverKey, card.value("userId").toString().toULongLong(),
                                                                       card.value("username").toString().toUtf8(),
                                                                       card.value("displayName").toString().toUtf8(),
                                                                       card.value("avatarHash").toString().toLatin1(),
                                                                       QByteArray::fromBase64(card.value("signPub").toString().toLatin1()),
                                                                       static_cast<qint64>(card.value("issuedAt").toDouble()),
                                                                       card.value("bannerHash").toString().toLatin1(), card.value("bio").toString().toUtf8(),
                                                                       card.value("customStatus").toString().toUtf8());
        return card.value("fp").toString() == fpOf(serverKey)
            && verified(serverKey, QByteArray::fromBase64(card.value("cardSig").toString().toLatin1()), message);
    }

    /** @brief A member event of @p kind about (@p fp, @p userId): joined names them by its card, left by its target. */
    static bool sawMemberEvent(ProtocolClient& c, const QString& kind, const QString& fp, const QString& userId, Frame* out = nullptr) {
        return awaitWhere(c, Magic::HubEvent, [&](const QJsonObject& o) {
            const QJsonObject who = o.value(kind == QLatin1String("joined") ? "card" : "target").toObject();
            return o.value("kind").toString() == kind && who.value("fp").toString() == fp && who.value("userId").toString() == userId;
        }, out, 20000);
    }

    static QJsonObject cardOf(const QJsonArray& cards, const QString& fp, const QString& userId) {
        for (const QJsonValue& v : cards)
            if (v.toObject().value("fp").toString() == fp && v.toObject().value("userId").toString() == userId) return v.toObject();
        return {};
    }

    /** @brief The owner of A, as a DM side account: its keys uploaded, so it gets a card. */
    bool ownerAsMember(QString* why) {
        owner_.userId = ownerId_;
        owner_.user = QStringLiteral("admin");
        owner_.pass = ownerPass_;
        owner_.signPub.resize(crypto_sign_PUBLICKEYBYTES);
        owner_.signPriv.resize(crypto_sign_SECRETKEYBYTES);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(owner_.signPub.data()), reinterpret_cast<unsigned char*>(owner_.signPriv.data()));
        owner_.dhHex = DmSide::randomHex(crypto_scalarmult_BYTES);
        owner_.keeper = sideA_->newDevice();
        return sideA_->connect(ownerC_, owner_, 0, why);
    }

    bool member(DmSide& side, const QString& prefix, Account& a, ProtocolClient& c, QString* why) {
        if (!side.registerAccount(prefix, &a)) {
            *why = QStringLiteral("could not register ") + prefix;
            return false;
        }
        if (!side.connect(c, a, 0, why)) return false;
        c.collect(200);
        return true;
    }

    /** @brief A played server with hub/v1, linked with A, invited to and taking part in the hub. */
    bool playedServer(FakeLinkPeer& peer, const QString& alias, quint64* seq, QString* why) {
        peer.setFeatures({ QStringLiteral("link/v1"), QStringLiteral("hub/v1") });
        if (addLink(*adminA_, alias, QStringLiteral("127.0.0.1:9"), peer.fingerprint()).status != 0) {
            *why = alias + QStringLiteral(": link not added");
            return false;
        }
        if (!peer.open(server_.port(), why) || !peer.hello(why)) return false;
        if (!waitState(*adminA_, alias, QStringLiteral("up"), 10000)) {
            *why = alias + QStringLiteral(": link not up");
            return false;
        }
        const Frame f = ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub_}, {"alias", alias} });
        FakeLinkPeer::ReceivedItem item;
        if (f.status != 0 || !peer.awaitItem(QStringLiteral("hub/invite"), &item)) {
            *why = alias + QStringLiteral(": no invite ") + describe(f.payload);
            return false;
        }
        peer.sendItem((*seq)++, QStringLiteral("hub/answer"), itemBody({ {"hub", hub_}, {"accept", true} }), true);
        const QString fp = fpOf(peer.publicKey());
        if (!waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub_), fp) == QLatin1String("member"); })) {
            *why = alias + QStringLiteral(": not taking part");
            return false;
        }
        return true;
    }

    /** @brief A member of a played server joins with a card it signs; @p secret gets the member's signing key. */
    bool playedJoin(FakeLinkPeer& peer, quint64* seq, quint64 userId, QByteArray* secret) {
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), sec(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(sec.data()));
        const qint64 issued = QDateTime::currentMSecsSinceEpoch();
        const QByteArray username = QByteArray("played") + QByteArray::number(userId);
        const QByteArray message = synapsys::network::hubMemberMessage(keyA_, hub_.toLatin1(), peer.publicKey(), userId, username, "", "", pub, issued);
        const QJsonObject card{ {"fp", fpOf(peer.publicKey())}, {"userId", QString::number(userId)}, {"username", QString::fromLatin1(username)},
                                {"displayName", ""}, {"avatarHash", ""}, {"signPub", b64(pub)}, {"issuedAt", static_cast<double>(issued)},
                                {"cardSig", b64(peer.signAsServer(message))} };
        peer.sendItem((*seq)++, QStringLiteral("hub/join"), itemBody({ {"hub", hub_}, {"card", card} }));
        FakeLinkPeer::ReceivedItem joined;
        for (int i = 0; i < 6; ++i) {
            drainAll();
            if (!peer.awaitItem(QStringLiteral("hub/joined"), &joined)) return false;
            const QJsonObject o = QJsonDocument::fromJson(joined.body).object();
            if (o.value("userId").toString() != QString::number(userId)) continue;
            if (secret) *secret = sec;
            return o.value("ok").toBool();
        }
        return false;
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        QHash<QString, QString> env{
            {"PLEXUS_TEST_HOOKS", "1"},
            {"SEND_STALL_SECS", "3"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "60"},
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            {"MAX_PRELOGIN_PER_ADDRESS", "40"},
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            {"QUERY_RATE_LIMIT", "100000"},
            {"CHAT_RATE_LIMIT", "400"},
        };
        env.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        const bool startedB = b_.start(env, &extrasWhy_);
        env.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        if (!startedB || !c_.start(env, &extrasWhy_)) {
            extrasWhy_ = QStringLiteral("the second or third server did not start: ") + extrasWhy_;
            return;
        }

        Frame f;
        adminA_ = std::make_unique<ProtocolClient>();
        adminB_ = std::make_unique<ProtocolClient>();
        adminC_ = std::make_unique<ProtocolClient>();
        if (!loginOwner(*adminA_, &f) || f.status != 0 || !b_.loginOwner(*adminB_, nullptr) || !c_.loginOwner(*adminC_, nullptr)) {
            extrasWhy_ = QStringLiteral("an owner could not log in");
            return;
        }
        for (auto* c : { adminA_.get(), adminB_.get(), adminC_.get() }) c->collect(300);
        keyA_ = adminA_->serverIdentityKey();
        keyB_ = adminB_->serverIdentityKey();
        keyC_ = adminC_->serverIdentityKey();
        hexA_ = fpOf(keyA_);
        hexB_ = fpOf(keyB_);
        hexC_ = fpOf(keyC_);

        // A–B and A–C; B and C know nothing of each other.
        const QString fpA = ownFingerprint(*adminA_);
        const QString fpB = ownFingerprint(*adminB_);
        const QString fpC = ownFingerprint(*adminC_);
        const bool linked = addLink(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0
                         && addLink(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0
                         && addLink(*adminA_, QStringLiteral("basalt"), addressOf(c_.port()), fpC).status == 0
                         && addLink(*adminC_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0;
        if (!linked || !waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up")) || !waitState(*adminA_, QStringLiteral("basalt"), QStringLiteral("up"))
            || !waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")) || !waitState(*adminC_, QStringLiteral("syntagma"), QStringLiteral("up"))) {
            extrasWhy_ = QStringLiteral("the links did not come up");
            return;
        }

        sideA_ = std::make_unique<DmSide>(server_.port(), [this](ProtocolClient& c) {
            Frame login;
            return loginOwner(c, &login) && login.status == 0;
        });
        sideB_ = std::make_unique<DmSide>(b_.port(), [this](ProtocolClient& c) { return b_.loginOwner(c, nullptr); });
        sideC_ = std::make_unique<DmSide>(c_.port(), [this](ProtocolClient& c) { return c_.loginOwner(c, nullptr); });
        QString why;
        if (!ownerAsMember(&why) || !member(*sideA_, QStringLiteral("aone"), a1_, a1C_, &why) || !member(*sideA_, QStringLiteral("atwo"), a2_, a2C_, &why)
            || !member(*sideA_, QStringLiteral("athree"), a3_, a3C_, &why) || !member(*sideB_, QStringLiteral("bone"), b1_, b1C_, &why)
            || !member(*sideB_, QStringLiteral("btwo"), b2_, b2C_, &why) || !member(*sideB_, QStringLiteral("bthree"), b3_, b3C_, &why)
            || !member(*sideC_, QStringLiteral("cone"), c1_, c1C_, &why) || !member(*sideC_, QStringLiteral("ctwo"), c2_, c2C_, &why)) {
            extrasWhy_ = QStringLiteral("the members could not be set up: ") + why;
            return;
        }
        owner = { &owner_, &ownerC_, 'A' };
        a1 = { &a1_, &a1C_, 'A' };
        a2 = { &a2_, &a2C_, 'A' };
        a3 = { &a3_, &a3C_, 'A' };
        b1 = { &b1_, &b1C_, 'B' };
        b2 = { &b2_, &b2C_, 'B' };
        b3 = { &b3_, &b3C_, 'B' };
        c1 = { &c1_, &c1C_, 'C' };
        c2 = { &c2_, &c2C_, 'C' };
        everyone_ = { adminA_.get(), adminB_.get(), adminC_.get(), &ownerC_, &a1C_, &a2C_, &a3C_, &b1C_, &b2C_, &b3C_, &c1C_, &c2C_ };
        extrasUp_ = true;
    }

    void cleanupTestCase() {
        everyone_.clear();
        adminA_.reset();
        adminB_.reset();
        adminC_.reset();
        b_.fixture().stop();
        c_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void everyoneJoinsAHubOfThreeServers() {
        REQUIRE_ALL();

        // The owner hosts it (and so owns it); B and C take part; an announcement channel beside the lobby.
        Frame f = ask(ownerC_, Magic::HubNew, Magic::HubNewResponse, { {"name", QStringLiteral("Basalt Hall")}, {"description", QStringLiteral("ranks")} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        hub_ = f.payload.value("hub").toString();
        for (const char* alias : { "kestrel", "basalt" })
            QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub_}, {"alias", alias} }).status == 0);
        for (ProtocolClient* admin : { adminB_.get(), adminC_.get() }) {
            QVERIFY(waitUntil([&] { return adminPage(*admin).value("invites").toArray().size() == 1; }));
            QVERIFY(ask(*admin, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub_}, {"accept", true} }).status == 0);
        }
        QVERIFY(waitUntil([&] {
            const QJsonObject hosted = hostedNamed(adminPage(*adminA_), hub_);
            return serverState(hosted, hexB_) == QLatin1String("member") && serverState(hosted, hexC_) == QLatin1String("member");
        }));
        f = ask(*adminA_, Magic::HubChannel, Magic::HubChannelResponse, { {"hub", hub_}, {"op", "add"}, {"name", "news"}, {"type", "announcement"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        news_ = f.payload.value("channel").toString();

        for (const M& m : { owner, a1, a2, a3, b1, b2, b3, c1, c2 }) QVERIFY2(joinAndWait(m), qPrintable(m.a->user));
        lobby_ = channelObject(listed(b1C_, hub_), QStringLiteral("lobby")).value("id").toString();
        QVERIFY(lobby_.size() == 32);
        QVERIFY(waitUntil([&] { return !channelObject(listed(c1C_, hub_), QStringLiteral("news")).isEmpty(); }));
        QCOMPARE(members(c1).payload.value("total").toInt(), 9);
    }

    void ranksActOnlyBelowThemselves() {
        REQUIRE_ALL();
        for (ProtocolClient* c : { &a1C_, &c1C_ }) c->forget();

        // The owner (signed, at home) makes b1 an admin: a role event reaches A's members and C's.
        QCOMPARE(act(owner, { {"op", "role"}, {"target", target(b1)}, {"role", "admin"} }), QStringLiteral("stored"));
        for (ProtocolClient* viewer : { &a1C_, &c1C_ }) {
            Frame e;
            QVERIFY(awaitWhere(*viewer, Magic::HubEvent, [&](const QJsonObject& o) {
                return o.value("kind").toString() == QLatin1String("role") && o.value("role").toString() == QLatin1String("admin")
                    && o.value("target").toObject() == target(b1);
            }, &e));
            QCOMPARE(e.payload.value("hostFp").toString(), viewer == &a1C_ ? QString() : hexA_);
        }

        // The members list names the owner and the admin, on every page.
        Frame f = members(c1);
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(roleIn(f.payload.value("roles").toArray(), owner), QStringLiteral("owner"));
        QCOMPARE(roleIn(f.payload.value("roles").toArray(), b1), QStringLiteral("admin"));
        QCOMPARE(f.payload.value("admins").toArray().size(), 2);
        // A page names its offset, here and over the link.
        for (const M& m : { a1, c1 }) {
            const Frame page = ask(*m.c, Magic::HubMembers, Magic::HubMembersResponse,
                                   { {"hostFp", hostFp(m)}, {"hub", hub_}, {"offset", 3}, {"limit", 2} });
            QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
            QCOMPARE(page.payload.value("offset").toInt(), 3);
            QCOMPARE(page.payload.value("members").toArray().size(), 2);
        }

        // b1, an admin on another server, makes c1 a moderator, and b2 one and back; it makes no admins.
        QCOMPARE(act(b1, { {"op", "role"}, {"target", target(c1)}, {"role", "moderator"} }), QStringLiteral("stored"));
        QCOMPARE(act(b1, { {"op", "role"}, {"target", target(b2)}, {"role", "moderator"} }), QStringLiteral("stored"));
        QCOMPARE(act(b1, { {"op", "role"}, {"target", target(b2)}, {"role", "member"} }), QStringLiteral("stored"));
        QCOMPARE(act(b1, { {"op", "role"}, {"target", target(a1)}, {"role", "admin"} }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(b1, { {"op", "role"}, {"target", target(owner)}, {"role", "member"} }), QStringLiteral("NOT_ALLOWED"));
        // A moderator gives no roles; nobody acts on their own rank.
        QCOMPARE(act(c1, { {"op", "role"}, {"target", target(a2)}, {"role", "moderator"} }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(b1, { {"op", "role"}, {"target", target(b1)}, {"role", "moderator"} }), QStringLiteral("NOT_ALLOWED"));

        // The host's operator: a3 an admin; the owner's rank is no role to change; a member not in the hub has none.
        f = adminRole(hexA_, a3_.userId, QStringLiteral("role"), QStringLiteral("admin"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(adminRole(hexA_, ownerId_, QStringLiteral("role"), QStringLiteral("member")).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(adminRole(hexA_, QStringLiteral("999999"), QStringLiteral("role"), QStringLiteral("moderator")).payload.value("error").toString(),
                 QStringLiteral("NOT_MEMBER"));
        QCOMPARE(ask(a1C_, Magic::HubAdminRole, Magic::HubAdminRoleResponse,
                     { {"hub", hub_}, {"fp", hexA_}, {"userId", a2_.userId}, {"op", "role"}, {"role", "admin"} }).payload.value("error").toString(),
                 QStringLiteral("NOT_ALLOWED"));

        // HUB_ROLES: moderators and up; bans only for admins and up.
        QCOMPARE(roles(a1).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        f = roles(c1);
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const QJsonArray seen = f.payload.value("roles").toArray();
        QCOMPARE(roleIn(seen, c1), QStringLiteral("moderator"));
        QCOMPARE(roleIn(seen, a3), QStringLiteral("admin"));
        QCOMPARE(roleIn(seen, b2), QStringLiteral("member"));
        QVERIFY(!cardOf(f.payload.value("cards").toArray(), hexB_, b1_.userId).isEmpty());
        QVERIFY(roles(b1).status == 0);

        // The host audits the role changes.
        const auto rows = server_.query(QStringLiteral("SELECT action FROM audit_log WHERE action = 'plexus.hub_role'"));
        QVERIFY2(rows.size() >= 4, qPrintable(QString::number(rows.size())));
    }

    void theOperatorReadsAHubItNeverJoined() {
        REQUIRE_ALL();

        // A second hub the owner made from Settings and never joined.
        const Frame f = ask(*adminA_, Magic::HubNew, Magic::HubNewResponse, { {"name", QStringLiteral("Quiet Room")} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        hub2_ = f.payload.value("hub").toString();
        Frame r = ask(*adminA_, Magic::HubRoles, Magic::HubRolesResponse, { {"hostFp", ""}, {"hub", hub2_} });
        QVERIFY2(r.status == 0, qPrintable(describe(r.payload)));
        QCOMPARE(r.payload.value("roles").toArray().size(), 1);
        QVERIFY(r.payload.value("bans").isArray());
        r = ask(*adminA_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", ""}, {"hub", hub2_}, {"offset", 0}, {"limit", 50} });
        QVERIFY2(r.status == 0, qPrintable(describe(r.payload)));
        QCOMPARE(r.payload.value("total").toInt(), 0);

        // A member who is no operator reads neither.
        QCOMPARE(ask(a1C_, Magic::HubRoles, Magic::HubRolesResponse, { {"hostFp", ""}, {"hub", hub2_} }).payload.value("error").toString(),
                 QStringLiteral("NOT_MEMBER"));
        QCOMPARE(ask(a1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", ""}, {"hub", hub2_}, {"offset", 0}, {"limit", 50} })
                     .payload.value("error").toString(), QStringLiteral("NOT_MEMBER"));
    }

    void aModeratorRemovesPostsOfLowerRanks() {
        REQUIRE_ALL();

        // a1 posts; c1, a moderator on C, removes it: b1 (B) and a2 (A) see it go, signed by c1.
        QString postId;
        QCOMPARE(post(a1, lobby_, QStringLiteral("a member's words"), &postId), QStringLiteral("stored"));
        for (ProtocolClient* c : { &b1C_, &a2C_ }) c->forget();
        QCOMPARE(act(c1, { {"op", "remove"}, {"channel", lobby_}, {"postId", postId} }), QStringLiteral("stored"));
        for (ProtocolClient* viewer : { &b1C_, &a2C_ }) {
            Frame e;
            QVERIFY(sawEvent(*viewer, QStringLiteral("remove"), postId, &e));
            const QJsonObject gone = e.payload.value("post").toObject();
            QVERIFY(!gone.contains("text"));
            QCOMPARE(gone.value("removed").toObject().value("by").toObject().value("userId").toString(), c1_.userId);
            QCOMPARE(e.payload.value("actor").toObject().value("userId").toString(), c1_.userId);
            const QJsonObject card = cardOf(e.payload.value("cards").toArray(), hexC_, c1_.userId);
            QVERIFY2(removalValid(gone, card, lobby_, keyC_), qPrintable(describe(e.payload)));
        }

        // In everyone's history it is gone as a deleted post is: no words; the moderator's card comes with the page.
        Frame page;
        const QJsonObject inHistory = postWithId(history(b2, lobby_, 50, 0, &page), postId);
        QVERIFY(inHistory.contains("removed") && !inHistory.contains("text") && !inHistory.contains("sig"));
        QVERIFY(removalValid(inHistory, cardOf(page.payload.value("cards").toArray(), hexC_, c1_.userId), lobby_, keyC_));

        // Not an admin's post, not one's own, not one removed already; a member removes nothing.
        QString adminPost, ownPost, otherPost;
        QCOMPARE(post(b1, lobby_, QStringLiteral("an admin's words"), &adminPost), QStringLiteral("stored"));
        QCOMPARE(post(c1, lobby_, QStringLiteral("a moderator's words"), &ownPost), QStringLiteral("stored"));
        QCOMPARE(post(a2, lobby_, QStringLiteral("more words"), &otherPost), QStringLiteral("stored"));
        QCOMPARE(act(c1, { {"op", "remove"}, {"channel", lobby_}, {"postId", adminPost} }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(c1, { {"op", "remove"}, {"channel", lobby_}, {"postId", ownPost} }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(c1, { {"op", "remove"}, {"channel", lobby_}, {"postId", postId} }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(a3, { {"op", "remove"}, {"channel", lobby_}, {"postId", ownPost} }), QStringLiteral("stored"));   // an admin, above
        QCOMPARE(act(a1, { {"op", "remove"}, {"channel", lobby_}, {"postId", otherPost} }), QStringLiteral("NOT_ALLOWED"));

        // Neither its author edits nor anyone reacts to a removed post.
        QCOMPARE(act(a1, { {"op", "edit"}, {"channel", lobby_}, {"postId", postId}, {"text", "back"} }), QStringLiteral("NOT_FOUND"));
        QCOMPARE(act(b2, { {"op", "react"}, {"channel", lobby_}, {"postId", postId}, {"emoji", QString::fromUtf8("\xf0\x9f\x91\x8d")} }),
                 QStringLiteral("NOT_FOUND"));
        QVERIFY(!server_.query(QStringLiteral("SELECT action FROM audit_log WHERE action = 'plexus.hub_remove'")).isEmpty());
    }

    void pinsComeNewestFirstUpToFifty() {
        REQUIRE_ALL();

        QString first, second;
        QCOMPARE(post(a2, lobby_, QStringLiteral("pin me"), &first), QStringLiteral("stored"));
        QCOMPARE(post(owner, lobby_, QStringLiteral("pin me too"), &second), QStringLiteral("stored"));
        a2Root_ = first;

        // c1 pins one, the owner the other: B sees the pin; the page has the newest pin first.
        b1C_.forget();
        QCOMPARE(act(c1, { {"op", "pin"}, {"channel", lobby_}, {"postId", first} }), QStringLiteral("stored"));
        Frame e;
        QVERIFY(sawEvent(b1C_, QStringLiteral("pin"), first, &e));
        QVERIFY(e.payload.value("post").toObject().value("pinned").toBool());
        QThread::msleep(5);
        QCOMPARE(act(owner, { {"op", "pin"}, {"channel", lobby_}, {"postId", second} }), QStringLiteral("stored"));
        Frame page = pins(b1, lobby_);
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
        QCOMPARE(idsOf(page.payload.value("posts").toArray()), (QStringList{ second, first }));
        QVERIFY(!page.payload.value("more").toBool());
        QVERIFY(postWithId(history(c2, lobby_), first).value("pinned").toBool());

        // c1 unpins: gone from the page; a pin older than that change is a replay; a member pins nothing.
        const qint64 before = QDateTime::currentMSecsSinceEpoch() - 2000;
        b1C_.forget();
        QCOMPARE(act(c1, { {"op", "unpin"}, {"channel", lobby_}, {"postId", first} }), QStringLiteral("stored"));
        QVERIFY(sawEvent(b1C_, QStringLiteral("unpin"), first));
        QCOMPARE(idsOf(pins(c1, lobby_).payload.value("posts").toArray()), QStringList{ second });
        QCOMPARE(settle(c1, [&] { return sign(c1, { {"op", "pin"}, {"channel", lobby_}, {"postId", first} }, before); }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(a1, { {"op", "pin"}, {"channel", lobby_}, {"postId", first} }), QStringLiteral("NOT_ALLOWED"));

        // A deleted post loses its pin.
        QCOMPARE(act(owner, { {"op", "delete"}, {"channel", lobby_}, {"postId", second} }), QStringLiteral("stored"));
        QVERIFY(pins(a1, lobby_).payload.value("posts").toArray().isEmpty());

        // Fifty pins in a channel of their own; the fifty-first is refused.
        Frame f = ask(*adminA_, Magic::HubChannel, Magic::HubChannelResponse, { {"hub", hub_}, {"op", "add"}, {"name", "boards"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const QString boards = f.payload.value("channel").toString();
        QStringList posted;
        const std::vector<M> writers{ owner, a1, a2, a3, b2 };
        for (int i = 0; i < 51; ++i) {
            QString id;
            QCOMPARE(post(writers[static_cast<std::size_t>(i) % writers.size()], boards, QStringLiteral("board %1").arg(i), &id), QStringLiteral("stored"));
            posted << id;
        }
        const std::vector<M> pinners{ owner, a3, b1, c1 };
        for (int i = 0; i < 50; ++i)
            QCOMPARE(act(pinners[static_cast<std::size_t>(i) % pinners.size()], { {"op", "pin"}, {"channel", boards}, {"postId", posted.at(i)} }),
                     QStringLiteral("stored"));
        QCOMPARE(act(owner, { {"op", "pin"}, {"channel", boards}, {"postId", posted.at(50)} }), QStringLiteral("NOT_ALLOWED"));
        page = pins(c2, boards);
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
        QCOMPARE(page.payload.value("posts").toArray().size(), 50);
        QVERIFY(!page.payload.value("more").toBool());
    }

    void repliesLiveInThreadsOfTheirOwn() {
        REQUIRE_ALL();
        QVERIFY(!a2Root_.isEmpty());
        const qint64 lastBefore = static_cast<qint64>(channelObject(listed(a1C_, hub_), QStringLiteral("lobby")).value("last").toDouble());

        // b1 replies from B: the event is a post with its thread and its root's count, seen by c1 and a1.
        for (ProtocolClient* c : { &c1C_, &a1C_ }) c->forget();
        QString reply1 = randomId();
        Frame state;
        QCOMPARE(act(b1, { {"op", "reply"}, {"channel", lobby_}, {"postId", reply1}, {"thread", a2Root_}, {"text", "first reply"} }, nullptr, &state),
                 QStringLiteral("stored"));
        QCOMPARE(state.payload.value("seq").toInt(), 1);
        for (ProtocolClient* viewer : { &c1C_, &a1C_ }) {
            Frame e;
            QVERIFY(sawEvent(*viewer, QStringLiteral("post"), reply1, &e));
            QCOMPARE(e.payload.value("post").toObject().value("thread").toString(), a2Root_);
            const QJsonObject root = e.payload.value("root").toObject();
            QCOMPARE(root.value("postId").toString(), a2Root_);
            QCOMPARE(root.value("replies").toObject().value("count").toInt(), 1);
            QVERIFY(root.value("replies").toObject().value("last").toDouble() > 0);
        }

        // a1 replies at home: seq 2 of that thread. Replies never reach the channel's history, nor move its last.
        const QString reply2 = randomId();
        QCOMPARE(act(a1, { {"op", "reply"}, {"channel", lobby_}, {"postId", reply2}, {"thread", a2Root_}, {"text", "second reply"} }, nullptr, &state),
                 QStringLiteral("stored"));
        QCOMPARE(state.payload.value("seq").toInt(), 2);
        const QJsonArray main = history(c1, lobby_);
        QVERIFY(postWithId(main, reply1).isEmpty() && postWithId(main, reply2).isEmpty());
        QCOMPARE(postWithId(main, a2Root_).value("replies").toObject().value("count").toInt(), 2);
        QCOMPARE(static_cast<qint64>(channelObject(listed(a1C_, hub_), QStringLiteral("lobby")).value("last").toDouble()), lastBefore);

        // The thread's history, newest first, in pages.
        Frame page;
        QJsonArray replies = history(c1, lobby_, 1, 0, &page, a2Root_);
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
        QCOMPARE(idsOf(replies), QStringList{ reply2 });
        QVERIFY(page.payload.value("more").toBool());
        QCOMPARE(page.payload.value("thread").toString(), a2Root_);
        replies = history(c1, lobby_, 1, 2, &page, a2Root_);
        QCOMPARE(idsOf(replies), QStringList{ reply1 });
        QVERIFY(!page.payload.value("more").toBool());
        QCOMPARE(idsOf(history(a2, lobby_, 50, 0, nullptr, a2Root_)), (QStringList{ reply2, reply1 }));

        // No reply to a reply; no thread of a reply; replies are not pinned.
        QCOMPARE(act(c1, { {"op", "reply"}, {"channel", lobby_}, {"postId", randomId()}, {"thread", reply1}, {"text", "deeper"} }),
                 QStringLiteral("NOT_ALLOWED"));
        history(c1, lobby_, 5, 0, &page, reply1);
        QCOMPARE(page.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
        QCOMPARE(act(c1, { {"op", "pin"}, {"channel", lobby_}, {"postId", reply1} }), QStringLiteral("NOT_ALLOWED"));

        // Threads, newest reply first: a second root with a later reply comes first.
        QString root2;
        QCOMPARE(post(b2, lobby_, QStringLiteral("another root"), &root2), QStringLiteral("stored"));
        QCOMPARE(act(c2, { {"op", "reply"}, {"channel", lobby_}, {"postId", randomId()}, {"thread", root2}, {"text", "later"} }), QStringLiteral("stored"));
        Frame t = threads(b1, lobby_);
        QVERIFY2(t.status == 0, qPrintable(describe(t.payload)));
        QCOMPARE(idsOf(t.payload.value("roots").toArray()), (QStringList{ root2, a2Root_ }));
        t = threads(b1, lobby_, 1);
        QCOMPARE(idsOf(t.payload.value("roots").toArray()), QStringList{ root2 });
        QVERIFY(t.payload.value("more").toBool());
        const qint64 last = static_cast<qint64>(t.payload.value("roots").toArray().first().toObject().value("replies").toObject().value("last").toDouble());
        QCOMPARE(idsOf(threads(b1, lobby_, 1, last).payload.value("roots").toArray()), QStringList{ a2Root_ });

        // Every member replies in an announcement channel's threads, though only admins post there.
        QString news;
        QCOMPARE(post(owner, news_, QStringLiteral("the news"), &news), QStringLiteral("stored"));
        QCOMPARE(post(b2, news_, QStringLiteral("not mine to post"), &root2), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(b2, { {"op", "reply"}, {"channel", news_}, {"postId", randomId()}, {"thread", news}, {"text", "thanks"} }), QStringLiteral("stored"));

        // A reply deleted: its root counts one less, and the delete event says so.
        c1C_.forget();
        QCOMPARE(act(b1, { {"op", "delete"}, {"channel", lobby_}, {"postId", reply1} }), QStringLiteral("stored"));
        Frame e;
        QVERIFY(sawEvent(c1C_, QStringLiteral("delete"), reply1, &e));
        QCOMPARE(e.payload.value("root").toObject().value("replies").toObject().value("count").toInt(), 1);
    }

    void aKickedMemberMayJoinAgain() {
        REQUIRE_ALL();

        // b3 posts; c1 (a moderator) removes b3 from the hub: B tells b3's devices, the others see the member go.
        QString kept;
        QCOMPARE(post(b3, lobby_, QStringLiteral("before the kick"), &kept), QStringLiteral("stored"));
        for (ProtocolClient* c : { &b3C_, &a2C_ }) c->forget();
        QJsonObject kick;
        QCOMPARE(act(c1, { {"op", "kick"}, {"target", target(b3)} }, &kick), QStringLiteral("stored"));
        Frame out;
        QVERIFY(awaitWhere(b3C_, Magic::HubOut, [&](const QJsonObject& o) { return o.value("hub").toString() == hub_; }, &out, 20000));
        QCOMPARE(out.payload.value("hostFp").toString(), hexA_);
        QCOMPARE(out.payload.value("reason").toString(), QStringLiteral("removed"));
        QVERIFY(awaitWhere(a2C_, Magic::HubEvent, [&](const QJsonObject& o) {
            return o.value("kind").toString() == QLatin1String("out") && o.value("target").toObject() == target(b3);
        }, nullptr));
        QVERIFY(waitUntil([&] { return !listed(b3C_, hub_).value("joined").toBool(); }));
        QVERIFY(postWithId(history(a1, lobby_), kept).value("text").toString() == QLatin1String("before the kick"));

        // b3 joins again. The same kick sent again changes nothing; one with its opId but signed anew is refused.
        QVERIFY(joinAndWait(b3));
        b3C_.forget();
        QCOMPARE(resend(c1, kick), QStringLiteral("stored"));
        QVERIFY(!awaitWhere(b3C_, Magic::HubOut, [](const QJsonObject&) { return true; }, nullptr, 2500));
        QVERIFY(listed(b3C_, hub_).value("joined").toBool());
        QJsonObject resigned = sign(c1, { {"op", "kick"}, {"target", target(b3)} });
        const QString opId = kick.value("opId").toString();
        resigned.insert("opId", opId);
        resigned.insert("postId", opId);
        const QByteArray message = synapsys::network::hubPostMessage(keyA_, hub_.toLatin1(), hub_.toLatin1(), keyC_, c1_.userId.toULongLong(), "kick",
                                                                     opId.toLatin1(), static_cast<qint64>(resigned.value("time").toDouble()),
                                                                     blake(payloadOf(resigned)));
        resigned.insert("sig", b64(signWith(c1_.signPriv, message)));
        QCOMPARE(resend(c1, resigned), QStringLiteral("NOT_ALLOWED"));

        // At home on the host: a1 is told directly; nobody removes an admin.
        a1C_.forget();
        QCOMPARE(act(c1, { {"op", "kick"}, {"target", target(a1)} }), QStringLiteral("stored"));
        QVERIFY(awaitWhere(a1C_, Magic::HubOut, [&](const QJsonObject& o) {
            return o.value("hub").toString() == hub_ && o.value("hostFp").toString().isEmpty() && o.value("reason").toString() == QLatin1String("removed");
        }, nullptr));
        QVERIFY(joinAndWait(a1));
        QCOMPARE(act(c1, { {"op", "kick"}, {"target", target(b1)} }), QStringLiteral("NOT_ALLOWED"));
    }

    void aBanKeepsAMemberOutUntilUnbanned() {
        REQUIRE_ALL();

        // c2's posts and a reply of theirs.
        QString p1, p2, root;
        QCOMPARE(post(c2, lobby_, QStringLiteral("c2 one"), &p1), QStringLiteral("stored"));
        QCOMPARE(post(c2, lobby_, QStringLiteral("c2 two"), &p2), QStringLiteral("stored"));
        QCOMPARE(post(owner, lobby_, QStringLiteral("a root for c2"), &root), QStringLiteral("stored"));
        const QString reply = randomId();
        QCOMPARE(act(c2, { {"op", "reply"}, {"channel", lobby_}, {"postId", reply}, {"thread", root}, {"text", "c2 replies"} }), QStringLiteral("stored"));
        QCOMPARE(act(c2, { {"op", "react"}, {"channel", lobby_}, {"postId", root}, {"emoji", QString::fromUtf8("\xf0\x9f\x91\x8d")} }),
                 QStringLiteral("stored"));
        QCOMPARE(postWithId(history(b2, lobby_), root).value("reactions").toArray().size(), 1);

        // A moderator bans nobody; b1, an admin, bans c2 with their posts.
        QCOMPARE(act(c1, { {"op", "ban"}, {"target", target(c2)}, {"removePosts", false} }), QStringLiteral("NOT_ALLOWED"));
        for (ProtocolClient* c : { &c2C_, &a2C_, &b2C_ }) c->forget();
        QCOMPARE(act(b1, { {"op", "ban"}, {"target", target(c2)}, {"removePosts", true} }), QStringLiteral("stored"));
        Frame replyGone;
        QVERIFY(sawEvent(b2C_, QStringLiteral("remove"), reply, &replyGone));
        QCOMPARE(replyGone.payload.value("root").toObject().value("postId").toString(), root);
        QCOMPARE(replyGone.payload.value("root").toObject().value("replies").toObject().value("count").toInt(), 0);
        Frame out;
        QVERIFY(awaitWhere(c2C_, Magic::HubOut, [&](const QJsonObject& o) { return o.value("hub").toString() == hub_; }, &out, 20000));
        QCOMPARE(out.payload.value("reason").toString(), QStringLiteral("banned"));
        QVERIFY(sawEvent(a2C_, QStringLiteral("remove"), p1));
        a2C_.forget();
        QVERIFY(waitUntil([&] { return postWithId(history(a2, lobby_, 50, 0, nullptr, root), reply).contains("removed"); }));

        // Every post of theirs is removed (no signature: the ban took them), the reply too, and its root counts none.
        const QJsonArray main = history(b2, lobby_);
        for (const QString& id : { p1, p2 }) {
            const QJsonObject gone = postWithId(main, id);
            QVERIFY2(gone.contains("removed") && !gone.contains("text") && !gone.value("removed").toObject().contains("sig"), qPrintable(describe(gone)));
        }
        QVERIFY(postWithId(history(b2, lobby_, 50, 0, nullptr, root), reply).contains("removed"));
        QCOMPARE(postWithId(main, root).value("replies").toObject().value("count").toInt(), 0);
        // Their reactions on others' posts went with them.
        QVERIFY(postWithId(main, root).value("reactions").toArray().isEmpty());

        // Joins are refused BANNED; admins see the ban.
        QCOMPARE(joinRefusal(c2), QStringLiteral("BANNED"));
        Frame r = roles(b1);
        QVERIFY2(r.status == 0, qPrintable(describe(r.payload)));
        bool listedBan = false;
        for (const QJsonValue& v : r.payload.value("bans").toArray())
            if (v.toObject().value("userId").toString() == c2_.userId && v.toObject().value("by").toObject().value("userId").toString() == b1_.userId)
                listedBan = true;
        QVERIFY(listedBan);
        QVERIFY(roles(c1).payload.value("bans").toArray().isEmpty());

        // The operator bans a2 at home: told directly, acts and joins refused BANNED.
        a2C_.forget();
        Frame f = adminRole(hexA_, a2_.userId, QStringLiteral("ban"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(awaitWhere(a2C_, Magic::HubOut, [&](const QJsonObject& o) { return o.value("reason").toString() == QLatin1String("banned"); }, nullptr));
        QString none;
        QCOMPARE(post(a2, lobby_, QStringLiteral("still here?"), &none), QStringLiteral("BANNED"));
        QCOMPARE(joinRefusal(a2), QStringLiteral("BANNED"));

        // Unbanned (signed by b1; by the operator), both join again; unbanning someone not banned finds nothing.
        QCOMPARE(act(b1, { {"op", "unban"}, {"target", target(c2)} }), QStringLiteral("stored"));
        QVERIFY(joinAndWait(c2));
        QVERIFY(adminRole(hexA_, a2_.userId, QStringLiteral("unban")).status == 0);
        QVERIFY(joinAndWait(a2));
        QCOMPARE(act(b1, { {"op", "unban"}, {"target", target(c2)} }), QStringLiteral("NOT_FOUND"));
        for (const char* action : { "plexus.hub_ban", "plexus.hub_unban", "plexus.hub_kick" })
            QVERIFY2(!server_.query(QStringLiteral("SELECT action FROM audit_log WHERE action = '%1'").arg(QLatin1String(action))).isEmpty(), action);
    }

    void anAdminOfAnotherServerKeepsTheChannels() {
        REQUIRE_ALL();

        // b1 adds a channel from B: everyone is told the channels changed, and the list has it.
        c1C_.forget();
        QCOMPARE(act(b1, { {"op", "channel"}, {"sub", "add"}, {"name", "chat"}, {"type", "text"} }), QStringLiteral("stored"));
        QVERIFY(awaitWhere(c1C_, Magic::HubEvent, [](const QJsonObject& o) { return o.value("kind").toString() == QLatin1String("channels"); }, nullptr));
        QString chat;
        QVERIFY(waitUntil([&] {
            chat = channelObject(listed(c1C_, hub_), QStringLiteral("chat")).value("id").toString();
            return !chat.isEmpty();
        }));

        // Renamed, moved and removed by b1; a moderator keeps no channels.
        QCOMPARE(act(b1, { {"op", "channel"}, {"sub", "rename"}, {"target", chat}, {"name", "chatter"} }), QStringLiteral("stored"));
        QVERIFY(waitUntil([&] { return !channelObject(listed(a1C_, hub_), QStringLiteral("chatter")).isEmpty(); }));
        QCOMPARE(act(b1, { {"op", "channel"}, {"sub", "move"}, {"target", chat}, {"position", 0} }), QStringLiteral("stored"));
        QCOMPARE(channelObject(listed(a1C_, hub_), QStringLiteral("chatter")).value("position").toInt(), 0);
        QCOMPARE(act(c1, { {"op", "channel"}, {"sub", "add"}, {"name", "mine"} }), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(b1, { {"op", "channel"}, {"sub", "remove"}, {"target", chat} }), QStringLiteral("stored"));
        QVERIFY(channelObject(listed(a1C_, hub_), QStringLiteral("chatter")).isEmpty());
    }

    void anOperatorBlockOnTheHostIsABan() {
        REQUIRE_ALL();

        // A's operator blocks b2 (17g-3a): out of the hub at once, as banned; joins refused BANNED while it stands.
        b2C_.forget();
        Frame f = ask(*adminA_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"fingerprint", hexB_}, {"userId", b2_.userId}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        Frame out;
        QVERIFY(awaitWhere(b2C_, Magic::HubOut, [&](const QJsonObject& o) { return o.value("hub").toString() == hub_; }, &out, 20000));
        QCOMPARE(out.payload.value("reason").toString(), QStringLiteral("banned"));
        QCOMPARE(joinRefusal(b2), QStringLiteral("BANNED"));

        // Unblocked, b2 joins again.
        f = ask(*adminA_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"fingerprint", hexB_}, {"userId", b2_.userId}, {"blocked", false} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(joinAndWait(b2));
    }

    void anOperatorBlockOnATakingPartServerHidesThePerson() {
        REQUIRE_ALL();

        // c1 has a root with a reply, pinned by the owner; b1 has a post.
        QString root, mine;
        QCOMPARE(post(c1, lobby_, QStringLiteral("c1's root"), &root), QStringLiteral("stored"));
        QCOMPARE(act(owner, { {"op", "reply"}, {"channel", lobby_}, {"postId", randomId()}, {"thread", root}, {"text", "on c1's"} }), QStringLiteral("stored"));
        QCOMPARE(act(owner, { {"op", "pin"}, {"channel", lobby_}, {"postId", root} }), QStringLiteral("stored"));
        QCOMPARE(post(b1, lobby_, QStringLiteral("b1's post"), &mine), QStringLiteral("stored"));
        QVERIFY(!postWithId(history(b1, lobby_), root).isEmpty());

        // B's operator blocks c1 (a server B is not linked with: by fingerprint and id).
        Frame f = ask(*adminB_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"fingerprint", hexC_}, {"userId", c1_.userId}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const auto unblock = qScopeGuard([&] {
            ask(*adminB_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"fingerprint", hexC_}, {"userId", c1_.userId}, {"blocked", false} });
        });

        // Nothing of c1's reaches B's members: history, threads, pins, and the cards with them.
        Frame page;
        QVERIFY(postWithId(history(b1, lobby_, 50, 0, &page), root).isEmpty());
        QVERIFY(cardOf(page.payload.value("cards").toArray(), hexC_, c1_.userId).isEmpty());
        QVERIFY(!idsOf(threads(b1, lobby_).payload.value("roots").toArray()).contains(root));
        QVERIFY(!idsOf(pins(b2, lobby_).payload.value("posts").toArray()).contains(root));
        // A's members still see it all.
        QVERIFY(!postWithId(history(a1, lobby_), root).isEmpty());
        QVERIFY(idsOf(pins(a1, lobby_).payload.value("posts").toArray()).contains(root));

        // Nor events: c1's post and reaction reach A's members, not B's.
        for (ProtocolClient* c : { &b1C_, &a1C_ }) c->forget();
        QString later;
        QCOMPARE(post(c1, lobby_, QStringLiteral("c1 again"), &later), QStringLiteral("stored"));
        QCOMPARE(act(c1, { {"op", "react"}, {"channel", lobby_}, {"postId", mine}, {"emoji", QString::fromUtf8("\xf0\x9f\x91\x8d")} }), QStringLiteral("stored"));
        QVERIFY(sawEvent(a1C_, QStringLiteral("post"), later));
        QVERIFY(sawEvent(a1C_, QStringLiteral("react"), mine));
        QVERIFY(!sawEvent(b1C_, QStringLiteral("post"), later, nullptr, 2500));
        QVERIFY(!sawEvent(b1C_, QStringLiteral("react"), mine, nullptr, 1000));
    }

    void membersHearOfJoinsAndLeaves() {
        REQUIRE_ALL();

        // c2 leaves from C: A's members and B's hear it.
        for (ProtocolClient* c : { &a1C_, &b1C_ }) c->forget();
        QVERIFY(ask(c2C_, Magic::HubLeave, Magic::HubLeaveResponse, { {"hostFp", hexA_}, {"hub", hub_} }).status == 0);
        Frame e;
        QVERIFY(sawMemberEvent(a1C_, QStringLiteral("left"), hexC_, c2_.userId, &e));
        QCOMPARE(e.payload.value("reason").toString(), QStringLiteral("left"));
        QVERIFY(sawMemberEvent(b1C_, QStringLiteral("left"), hexC_, c2_.userId));

        // c2 joins again: the card comes with the event and verifies; its server as each viewer's server names it (B knows C
        // only from the host: viaHost, the host's key).
        for (ProtocolClient* c : { &a1C_, &b1C_ }) c->forget();
        QVERIFY(joinAndWait(c2));
        QVERIFY(sawMemberEvent(a1C_, QStringLiteral("joined"), hexC_, c2_.userId, &e));
        QVERIFY2(cardValid(e.payload.value("card").toObject(), keyC_), qPrintable(describe(e.payload)));
        QCOMPARE(e.payload.value("hostFp").toString(), QString());
        QVERIFY(!e.payload.value("server").toObject().value("viaHost").toBool());
        QCOMPARE(e.payload.value("server").toObject().value("alias").toString(), QStringLiteral("basalt"));
        QVERIFY(sawMemberEvent(b1C_, QStringLiteral("joined"), hexC_, c2_.userId, &e));
        const QJsonObject server = e.payload.value("server").toObject();
        QVERIFY(server.value("viaHost").toBool());
        QVERIFY(!server.value("host").toBool());
        const QByteArray viaHost = QByteArray::fromBase64(server.value("serverKey").toString().toLatin1());
        QCOMPARE(viaHost, keyC_);
        QVERIFY(cardValid(e.payload.value("card").toObject(), viaHost));

        // A member of the host leaves and joins at home: B hears both, the host as B's own link names it.
        for (ProtocolClient* c : { &b1C_, &c1C_ }) c->forget();
        QVERIFY(ask(a1C_, Magic::HubLeave, Magic::HubLeaveResponse, { {"hostFp", ""}, {"hub", hub_} }).status == 0);
        QVERIFY(sawMemberEvent(b1C_, QStringLiteral("left"), hexA_, a1_.userId));
        QVERIFY(joinAndWait(a1));
        QVERIFY(sawMemberEvent(c1C_, QStringLiteral("joined"), hexA_, a1_.userId, &e));
        QVERIFY(sawMemberEvent(b1C_, QStringLiteral("joined"), hexA_, a1_.userId, &e));
        QVERIFY(e.payload.value("server").toObject().value("host").toBool());
        QVERIFY(!e.payload.value("server").toObject().value("viaHost").toBool());
        QCOMPARE(e.payload.value("server").toObject().value("alias").toString(), QStringLiteral("syntagma"));
        QVERIFY(cardValid(e.payload.value("card").toObject(), keyA_));
    }

    void aCardSignsTheBioAndStatusOfOneWhoSharesThem() {
        REQUIRE_ALL();

        // c2 sets a bio and a status: the card is issued again with them (version 2), and nothing in it may change.
        a1C_.forget();
        c2C_.send(Magic::Update, { {"bio", QStringLiteral("Makes\nbenches")}, {"customStatus", QStringLiteral("At the workshop")} });
        Frame e;
        QVERIFY(sawMemberEvent(a1C_, QStringLiteral("joined"), hexC_, c2_.userId, &e));
        QJsonObject card = e.payload.value("card").toObject();
        QCOMPARE(card.value("bio").toString(), QStringLiteral("Makes\nbenches"));
        QCOMPARE(card.value("customStatus").toString(), QStringLiteral("At the workshop"));
        QVERIFY2(cardValid(card, keyC_), qPrintable(describe(card)));
        card.insert("customStatus", QStringLiteral("At the market"));
        QVERIFY(!cardValid(card, keyC_));

        // Shared with nobody: the next card carries neither (version 1 again); back to everyone, both again.
        for (const char* audience : { "nobody", "everyone" }) {
            a1C_.forget();
            QCOMPARE(ask(c2C_, Magic::PlexusRequestsSet, Magic::PlexusRequestsSetResponse, { {"profile", audience} }).status, 0);
            QVERIFY(sawMemberEvent(a1C_, QStringLiteral("joined"), hexC_, c2_.userId, &e));
            card = e.payload.value("card").toObject();
            QCOMPARE(card.contains("bio"), qstrcmp(audience, "everyone") == 0);
            QVERIFY(cardValid(card, keyC_));
        }
    }

    void anAccountDeletedWithItsMessagesKeepsOthersRepliesReadable() {
        REQUIRE_ALL();

        // b3 has a root another member replied under, a reply under the owner's root, and a post nobody answered.
        QString root, lone, ownersRoot;
        QCOMPARE(post(b3, lobby_, QStringLiteral("b3's root"), &root), QStringLiteral("stored"));
        const QString othersReply = randomId();
        QCOMPARE(act(owner, { {"op", "reply"}, {"channel", lobby_}, {"postId", othersReply}, {"thread", root}, {"text", "the owner answers"} }),
                 QStringLiteral("stored"));
        QCOMPARE(post(owner, lobby_, QStringLiteral("the owner's root"), &ownersRoot), QStringLiteral("stored"));
        QCOMPARE(act(b3, { {"op", "reply"}, {"channel", lobby_}, {"postId", randomId()}, {"thread", ownersRoot}, {"text", "b3 answers"} }),
                 QStringLiteral("stored"));
        QCOMPARE(post(b3, lobby_, QStringLiteral("b3 alone"), &lone), QStringLiteral("stored"));
        QCOMPARE(postWithId(history(a1, lobby_), ownersRoot).value("replies").toObject().value("count").toInt(), 1);

        // b3 deletes its account at B, taking its messages: the host takes its posts, and the others hear it left.
        a1C_.forget();
        b3C_.send(Magic::AccountDelete, { {"current", b3_.pass}, {"removeMessages", true}, {"removeMetadata", false} });
        Frame f;
        QVERIFY(b3C_.await(Magic::AccountDeleteResponse, &f) && f.status == 0);
        Frame left;
        QVERIFY(sawMemberEvent(a1C_, QStringLiteral("left"), hexB_, b3_.userId, &left));
        QCOMPARE(left.payload.value("reason").toString(), QStringLiteral("deleted"));
        QVERIFY(waitUntil([&] { return postWithId(history(a1, lobby_), lone).isEmpty(); }, 30000));

        // The root others replied under stays without words; its thread stays readable; the owner's root counts none.
        const QJsonArray main = history(a1, lobby_);
        const QJsonObject stub = postWithId(main, root);
        QVERIFY2(stub.contains("removed") && !stub.contains("text") && !stub.value("removed").toObject().contains("sig"), qPrintable(describe(stub)));
        QCOMPARE(stub.value("removed").toObject().value("by").toObject().value("fp").toString(), hexA_);
        Frame page;
        QCOMPARE(idsOf(history(c1, lobby_, 50, 0, &page, root)), QStringList{ othersReply });
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
        QCOMPARE(postWithId(main, ownersRoot).value("replies").toObject().value("count").toInt(), 0);
        QVERIFY(history(a1, lobby_, 50, 0, nullptr, ownersRoot).isEmpty());
    }

    void aHubHoldsFiftyRoleHoldersAndForgedActsStrike() {
        REQUIRE_ALL();

        // Two played servers bring 52 members (each server joins at most 30 a minute).
        FakeLinkPeer heron, osprey;
        quint64 heronSeq = 1, ospreySeq = 1;
        QString why;
        QVERIFY2(playedServer(heron, QStringLiteral("heron"), &heronSeq, &why), qPrintable(why));
        QVERIFY2(playedServer(osprey, QStringLiteral("osprey"), &ospreySeq, &why), qPrintable(why));
        const QString hexH = fpOf(heron.publicKey());
        const QString hexO = fpOf(osprey.publicKey());
        QByteArray moderatorKey;
        for (quint64 i = 0; i < 26; ++i) {
            QVERIFY2(playedJoin(heron, &heronSeq, 700 + i, i == 0 ? &moderatorKey : nullptr), qPrintable(QString::number(700 + i)));
            QVERIFY2(playedJoin(osprey, &ospreySeq, 800 + i, nullptr), qPrintable(QString::number(800 + i)));
        }

        // Role holders up to fifty, by the operator; the fifty-first is refused, by the operator and by the owner.
        Frame r = roles(owner);
        QVERIFY2(r.status == 0, qPrintable(describe(r.payload)));
        int holders = r.payload.value("roles").toArray().size() - 1;   // the owner holds no role row
        QVERIFY(holders < 50);
        quint64 next = 700;
        while (holders < 50) {
            const QString fp = next < 726 ? hexH : hexO;
            const quint64 id = next < 726 ? next : next - 726 + 800;
            const Frame f = adminRole(fp, QString::number(id), QStringLiteral("role"), QStringLiteral("moderator"));
            QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
            ++holders;
            ++next;
        }
        QCOMPARE(adminRole(hexO, QStringLiteral("825"), QStringLiteral("role"), QStringLiteral("moderator")).payload.value("error").toString(),
                 QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(act(owner, { {"op", "role"}, {"target", QJsonObject{ {"fp", hexO}, {"userId", "824"} }}, {"role", "moderator"} }),
                 QStringLiteral("NOT_ALLOWED"));
        r = roles(owner);
        QCOMPARE(r.payload.value("roles").toArray().size(), 51);

        // heron's 700, a moderator now, removes a member's post with a valid act: stored.
        QString target;
        QCOMPARE(post(a3, lobby_, QStringLiteral("for heron"), &target), QStringLiteral("stored"));
        QString victim;
        QCOMPARE(post(b2, lobby_, QStringLiteral("for heron to remove"), &victim), QStringLiteral("stored"));
        const auto playedAct = [&](const QString& postId, const QByteArray& sig, qint64 time) {
            return itemBody({ {"hub", hub_}, {"opId", randomId()}, {"userId", "700"}, {"op", "remove"}, {"channel", lobby_}, {"postId", postId},
                              {"time", static_cast<double>(time)}, {"sig", b64(sig)} });
        };
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const QByteArray good = signWith(moderatorKey, synapsys::network::hubPostMessage(keyA_, hub_.toLatin1(), lobby_.toLatin1(), heron.publicKey(),
                                                                                          700, "remove", victim.toLatin1(), now, blake(QByteArray())));
        heron.sendItem(heronSeq++, QStringLiteral("hub/op"), playedAct(victim, good, now));
        FakeLinkPeer::ReceivedItem state;
        QVERIFY(heron.awaitItem(QStringLiteral("hub/opstate"), &state, 15000));
        QCOMPARE(QJsonDocument::fromJson(state.body).object().value("state").toString(), QStringLiteral("stored"));
        QVERIFY(postWithId(history(a1, lobby_), victim).contains("removed"));

        // Forged removals: refused BAD_SIGNATURE, each a strike; the fifth pauses the link.
        for (int i = 0; i < 5 && heron.connected(); ++i) {
            heron.sendItem(heronSeq++, QStringLiteral("hub/op"), playedAct(target, QByteArray(64, '\x0b'), QDateTime::currentMSecsSinceEpoch()));
            if (i == 0) {
                FakeLinkPeer::ReceivedItem refused;
                QVERIFY(heron.awaitItem(QStringLiteral("hub/opstate"), &refused, 15000));
                QCOMPARE(QJsonDocument::fromJson(refused.body).object().value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
            } else {
                heron.service(400);
            }
        }
        QVERIFY(waitState(*adminA_, QStringLiteral("heron"), QStringLiteral("paused"), 15000));
        QVERIFY(!postWithId(history(a1, lobby_), target).contains("removed"));
    }

    void aServerLeavingTellsTheOthersToFetchTheMembers() {
        REQUIRE_ALL();

        // C withdraws: its members are out at once; A's members and B's are told to fetch the list again.
        for (ProtocolClient* c : { &a1C_, &b1C_ }) c->forget();
        QVERIFY(ask(*adminC_, Magic::HubWithdraw, Magic::HubWithdrawResponse, { {"hostFp", hexA_}, {"hub", hub_} }).status == 0);
        for (ProtocolClient* viewer : { &a1C_, &b1C_ })
            QVERIFY(awaitWhere(*viewer, Magic::HubEvent, [](const QJsonObject& o) { return o.value("kind").toString() == QLatin1String("members"); },
                               nullptr, 20000));
        QVERIFY(waitUntil([&] {
            for (const QJsonValue& v : members(a1).payload.value("members").toArray())
                if (v.toObject().value("fp").toString() == hexC_) return false;
            return true;
        }));
    }

    void anAnswerOverTheLinksByteBudgetIsRateLimitedAtOnce() {
        REQUIRE_ALL();
        QString why;

        // Six more of B's members, to read the lobby.
        std::vector<Account> accounts(6);
        std::vector<std::unique_ptr<ProtocolClient>> clients;
        QVector<M> readers;
        for (int i = 0; i < 6; ++i) {
            clients.push_back(std::make_unique<ProtocolClient>());
            QVERIFY2(member(*sideB_, QStringLiteral("bread%1").arg(i), accounts[i], *clients.back(), &why), qPrintable(why));
            readers.append({ &accounts[i], clients.back().get(), 'B' });
            QVERIFY(joinAndWait(readers.last()));
        }

        // Thirty long posts: one page of history is a whole answer's worth of bytes.
        const M writers[] = { owner, a1, a2, a3 };
        for (int i = 0; i < 30; ++i) {
            QString id;
            QCOMPARE(post(writers[i % 4], lobby_, QString(3900, QLatin1Char('a' + i % 26)), &id), QStringLiteral("stored"));
        }
        Frame page;
        history(readers[0], lobby_, 50, 0, &page);
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
        QVERIFY(QJsonDocument(page.payload).toJson(QJsonDocument::Compact).size() > 64 * 1024);

        // Read in turns, each reader well inside its own limit of reads and the lane far below its frames: only the bytes run out.
        QVector<QList<qint64>> asked(readers.size());
        QElapsedTimer clock;
        clock.start();
        int pages = 1;
        qint64 tookMs = 0;
        QString refused;
        while (refused.isEmpty() && clock.elapsed() < 150000) {
            bool any = false;
            for (int i = 0; i < readers.size() && refused.isEmpty(); ++i) {
                QList<qint64>& times = asked[i];
                while (!times.isEmpty() && clock.elapsed() - times.first() > 10500) times.removeFirst();
                if (times.size() >= 15) continue;
                times.append(clock.elapsed());
                any = true;
                QElapsedTimer one;
                one.start();
                history(readers[i], lobby_, 50, 0, &page);
                if (page.status == 0) {
                    ++pages;
                } else {
                    refused = page.payload.value("error").toString();
                    tookMs = one.elapsed();
                }
            }
            if (!any) QTest::qWait(100);
        }

        // Refused in a few bytes, at once, not left to the member's home server to give up on.
        QVERIFY2(refused == QLatin1String("RATE_LIMITED"), qPrintable(describe(page.payload)));
        QVERIFY2(tookMs < 5000, qPrintable(QString::number(tookMs)));
        QVERIFY2(pages > 100, qPrintable(QString::number(pages)));
        qInfo().noquote() << pages << "pages before RATE_LIMITED, after" << clock.elapsed() << "ms";

        // Asked again shortly, it is answered.
        QTest::qWait(3000);
        history(readers[0], lobby_, 50, 0, &page);
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
    }
};

QTEST_GUILESS_MAIN(TestProtocolPlexusHub2)
#include "tst_protocol_plexus_hub2.moc"
