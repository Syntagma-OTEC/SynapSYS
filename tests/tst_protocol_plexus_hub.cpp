/**
 * @file tst_protocol_plexus_hub.cpp
 * @brief Plexus Hubs between real servers (17g-5, protocol 64, link feature "hub/v1").
 *
 * One part of the protocol tests, against three servers of its own: A (the
 * part's server, the host) and B and C, which take part. A is linked with B
 * ("kestrel" on A, "syntagma" on B) and with C ("basalt" on A, "syntagma" on
 * C); B and C are not linked with each other, so each knows the other's key
 * only as the host reports it (viaHost). All three run with
 * PLEXUS_TEST_HOOKS=1; A with small hub limits (2 hubs, 7 members, 3
 * servers). A peer the test plays itself (support/PlexusFixture.h) stands in
 * for a server that sends a forged card and forged acts.
 *
 * What is checked: only an operator runs a hub's settings; invites are
 * declined and accepted; members join at home and remotely, each with a card
 * their own server signed; posts, edits, deletes and reactions reach the
 * others live with signatures that verify against the author's card; a
 * forged card or act is refused (BAD_SIGNATURE) and strikes the link until
 * it pauses; announcement channels take posts from the hub admin only; with
 * the host offline history is HOST_OFFLINE and an act waits in the queue,
 * stored once it is back, deleted by HUB_UNSEND, told expired after its
 * life; history pages, the members list with viaHost servers, a member's
 * picture; HUB_FULL, HUBS_FULL, SERVERS_FULL; the host's rate limit; an
 * account deleted at home leaves the hub with its posts; withdraw,
 * remove-server, close and unlink, each seen at both ends.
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
using synapsys::test::ask;
using synapsys::test::waitUntil;
using synapsys::test::listed;
using synapsys::test::fpOf;

namespace {
    using Account = DmSide::Account;

    /** @brief Test hooks only (server HubHandler.h): the life of hub/op items. */
    constexpr Magic kTestHubTtl = static_cast<Magic>(0x001C00F3);
    constexpr Magic kTestHubTtlResponse = static_cast<Magic>(0x101C00F3);

    /** @brief A valid 1x1 PNG, as a client uploads an avatar. */
    const char* const kTinyPng = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";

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
}

/**
 * @class TestProtocolPlexusHub
 * @brief A hosts, B and C take part, a played peer forges.
 */
class TestProtocolPlexusHub : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusHub() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("400"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("MAX_HUBS_PER_SERVER"), QStringLiteral("2"));
        envOverrides_.insert(QStringLiteral("MAX_HUB_MEMBERS"), QStringLiteral("8"));
        envOverrides_.insert(QStringLiteral("MAX_HUB_SERVERS"), QStringLiteral("3"));
        envOverrides_.insert(QStringLiteral("MAX_CONNECTIONS_PER_ADDRESS"), QStringLiteral("60"));
        envOverrides_.insert(QStringLiteral("MAX_SESSIONS_PER_ACCOUNT"), QStringLiteral("12"));
        envOverrides_.insert(QStringLiteral("MAX_PRELOGIN_PER_ADDRESS"), QStringLiteral("40"));
        envOverrides_.insert(QStringLiteral("ACCEPT_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("LOGIN_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("PASSWORD_OP_RATE_LIMIT"), QStringLiteral("100000"));
    }

private:
    ExtraServer b_, c_;
    bool extrasUp_ = false;
    QString extrasWhy_;

    std::unique_ptr<ProtocolClient> adminA_, adminB_, adminC_;
    QByteArray keyA_, keyB_, keyC_;
    QString hexA_, hexB_, hexC_;
    std::unique_ptr<DmSide> sideA_, sideB_, sideC_;

    Account owner_, a1_, a2_, a3_, b1_, b2_, b3_, b4_, c1_;
    ProtocolClient ownerC_, a1C_, a2C_, a3C_, b1C_, b2C_, b3C_, b4C_, c1C_;

    QString hub1_, lobby_, news_, pages_;
    QString hub2_;

#define REQUIRE_ALL()                                                                   \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (!extrasUp_) QFAIL(qPrintable(extrasWhy_));                                  \
    } while (false)

    static QString addressOf(quint16 port) { return QStringLiteral("127.0.0.1:%1").arg(port); }
    static QString describe(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
    static QString hexOf(const QString& formatted) { return QString(formatted).remove(QLatin1Char(':')).toLower(); }
    static QByteArray itemBody(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }
    static QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }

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

    static Frame pause(ProtocolClient& c, const QString& alias, bool paused) {
        return ask(c, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", alias}, {"paused", paused} });
    }

    // --- Hubs ------------------------------------------------------------------------------------------------

    static QJsonObject adminPage(ProtocolClient& c) {
        return ask(c, Magic::HubAdminFetch, Magic::HubAdminFetchResponse, {}).payload;
    }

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

    static QString channelNamed(const QJsonObject& entry, const QString& name) {
        for (const QJsonValue& v : entry.value("channels").toArray())
            if (v.toObject().value("name").toString() == name) return v.toObject().value("id").toString();
        return QString();
    }

    static Frame newHub(ProtocolClient& admin, const QString& name, const QString& description = QString()) {
        return ask(admin, Magic::HubNew, Magic::HubNewResponse, { {"name", name}, {"description", description} });
    }

    /** @brief An act signed by @p a, from server @p authorKey, for hub @p hub on host @p hostKey. */
    static QJsonObject act(const Account& a, const QByteArray& hostKey, const QByteArray& authorKey, const QString& hostFp, const QString& hub,
                           const QString& channel, const QString& op, const QString& postId, const QString& payload = QString(),
                           QString* opIdOut = nullptr, qint64 at = 0) {
        const qint64 time = at > 0 ? at : QDateTime::currentMSecsSinceEpoch();
        const QByteArray bytes = payload.toUtf8();
        const QByteArray message = synapsys::network::hubPostMessage(hostKey, hub.toLatin1(), channel.toLatin1(), authorKey, a.userId.toULongLong(),
                                                           op.toLatin1(), postId.toLatin1(), time, blake(bytes));
        const QString opId = randomId();
        if (opIdOut) *opIdOut = opId;
        QJsonObject o{ {"hostFp", hostFp}, {"hub", hub}, {"opId", opId}, {"op", op}, {"channel", channel}, {"postId", postId},
                       {"time", static_cast<double>(time)}, {"sig", b64(signWith(a.signPriv, message))} };
        if (op == QLatin1String("post") || op == QLatin1String("edit")) o.insert("text", payload);
        if (op == QLatin1String("react") || op == QLatin1String("unreact")) o.insert("emoji", payload);
        return o;
    }

    /** @brief Whether @p card is signed by @p serverKey for @p hub on @p hostKey (as a viewer's client checks it). */
    static bool cardValid(const QJsonObject& card, const QByteArray& hostKey, const QString& hub, const QByteArray& serverKey) {
        const QByteArray message = synapsys::network::hubMemberMessage(hostKey, hub.toLatin1(), serverKey, card.value("userId").toString().toULongLong(),
                                                             card.value("username").toString().toUtf8(),
                                                             card.value("displayName").toString().toUtf8(),
                                                             card.value("avatarHash").toString().toLatin1(),
                                                             QByteArray::fromBase64(card.value("signPub").toString().toLatin1()),
                                                             static_cast<qint64>(card.value("issuedAt").toDouble()));
        return card.value("fp").toString() == fpOf(serverKey)
            && verified(serverKey, QByteArray::fromBase64(card.value("cardSig").toString().toLatin1()), message);
    }

    /** @brief Whether @p post (not deleted) verifies against @p card's signing key. */
    static bool postValid(const QJsonObject& post, const QJsonObject& card, const QByteArray& hostKey, const QString& hub, const QString& channel,
                          const QByteArray& authorKey) {
        const QJsonObject author = post.value("author").toObject();
        const QByteArray message = synapsys::network::hubPostMessage(hostKey, hub.toLatin1(), channel.toLatin1(), authorKey,
                                                           author.value("userId").toString().toULongLong(), "post",
                                                           post.value("postId").toString().toLatin1(),
                                                           static_cast<qint64>(post.value("time").toDouble()),
                                                           blake(post.value("text").toString().toUtf8()));
        return verified(QByteArray::fromBase64(card.value("signPub").toString().toLatin1()),
                        QByteArray::fromBase64(post.value("sig").toString().toLatin1()), message);
    }

    static QJsonArray history(ProtocolClient& c, const QString& hostFp, const QString& hub, const QString& channel, int limit = 50,
                              qint64 before = 0, Frame* out = nullptr) {
        QJsonObject req{ {"hostFp", hostFp}, {"hub", hub}, {"channel", channel}, {"limit", limit} };
        if (before > 0) req.insert("before", static_cast<double>(before));
        const Frame f = ask(c, Magic::HubHistory, Magic::HubHistoryResponse, req);
        if (out) *out = f;
        return f.payload.value("posts").toArray();
    }

    static QJsonObject postWithId(const QJsonArray& posts, const QString& postId) {
        for (const QJsonValue& v : posts)
            if (v.toObject().value("postId").toString() == postId) return v.toObject();
        return {};
    }

    /** @brief Joins and waits until the member's list shows the hub joined. */
    bool joinAndWait(ProtocolClient& c, const QString& hostFp, const QString& hub) {
        const Frame f = ask(c, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hostFp}, {"hub", hub} });
        if (f.status != 0) {
            qWarning().noquote() << "join refused:" << describe(f.payload);
            return false;
        }
        return waitUntil([&] { return listed(c, hub).value("joined").toBool(); });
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
        const QJsonArray agreed = linkNamed(plexusPage(*adminA_), QStringLiteral("kestrel")).value("features").toArray();
        if (!agreed.contains(QStringLiteral("hub/v1"))) {
            extrasWhy_ = QStringLiteral("hub/v1 was not agreed: ") + QString::fromUtf8(QJsonDocument(agreed).toJson(QJsonDocument::Compact));
            return;
        }

        // Members on each server, keys uploaded; b1 with a picture.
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
            || !member(*sideB_, QStringLiteral("bfour"), b4_, b4C_, &why)
            || !member(*sideC_, QStringLiteral("cone"), c1_, c1C_, &why)) {
            extrasWhy_ = QStringLiteral("the members could not be set up: ") + why;
            return;
        }
        if (ask(b1C_, Magic::Update, Magic::UpdateResponse, { {"displayName", QStringLiteral("Bee One")}, {"avatar", QString::fromLatin1(kTinyPng)} }).status != 0) {
            extrasWhy_ = QStringLiteral("b1's picture was not taken");
            return;
        }
        extrasUp_ = true;
    }

    void cleanupTestCase() {
        adminA_.reset();
        adminB_.reset();
        adminC_.reset();
        b_.fixture().stop();
        c_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void onlyAnOperatorRunsHubs() {
        REQUIRE_ALL();
        QCOMPARE(newHub(a1C_, QStringLiteral("nope")).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(ask(a1C_, Magic::HubAdminFetch, Magic::HubAdminFetchResponse, {}).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(newHub(*adminA_, QString()).payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // The page says the limits.
        const QJsonObject page = adminPage(*adminA_);
        QCOMPARE(page.value("maxHosted").toInt(), 2);
        QCOMPARE(page.value("maxMembers").toInt(), 8);
        QCOMPARE(page.value("maxServers").toInt(), 3);
    }

    void invitesAreDeclinedAndAccepted() {
        REQUIRE_ALL();

        // The owner hosts a hub (with a lobby) and invites B.
        Frame f = ask(ownerC_, Magic::HubNew, Magic::HubNewResponse, { {"name", QStringLiteral("Kestrel Commons")}, {"description", QStringLiteral("shared")} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        hub1_ = f.payload.value("hub").toString();
        QVERIFY(hub1_.size() == 32);
        f = ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub1_}, {"alias", "kestrel"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub1_}, {"alias", "nobody"} }).payload.value("error").toString(),
                 QStringLiteral("NOT_LINKED"));

        // B sees the invite and declines: A takes B out.
        QVERIFY(waitUntil([&] { return adminPage(*adminB_).value("invites").toArray().size() == 1; }));
        QCOMPARE(adminPage(*adminB_).value("invites").toArray().first().toObject().value("name").toString(), QStringLiteral("Kestrel Commons"));
        f = ask(*adminB_, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"accept", false} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub1_), hexB_).isEmpty(); }));
        QVERIFY(adminPage(*adminB_).value("invites").toArray().isEmpty());

        // Again, and B accepts; then C.
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub1_}, {"alias", "kestrel"} }).status == 0);
        QVERIFY(waitUntil([&] { return adminPage(*adminB_).value("invites").toArray().size() == 1; }));
        QVERIFY(ask(*adminB_, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"accept", true} }).status == 0);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub1_), hexB_) == QLatin1String("member"); }));
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub1_}, {"alias", "basalt"} }).status == 0);
        QVERIFY(waitUntil([&] { return adminPage(*adminC_).value("invites").toArray().size() == 1; }));
        QVERIFY(ask(*adminC_, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"accept", true} }).status == 0);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub1_), hexC_) == QLatin1String("member"); }));

        // B's members see it, from the host's info: three servers, up, not joined.
        QJsonObject entry;
        QVERIFY(waitUntil([&] {
            entry = listed(b1C_, hub1_);
            return entry.value("servers").toInt() == 3;
        }));
        QCOMPARE(entry.value("hostFp").toString(), hexA_);
        QCOMPARE(entry.value("hostAlias").toString(), QStringLiteral("syntagma"));
        QVERIFY(entry.value("up").toBool());
        QVERIFY(!entry.value("joined").toBool());
        // Not joined: no channels, but how many there are (the lobby).
        QVERIFY(!entry.contains("channels"));
        QCOMPARE(entry.value("channelCount").toInt(), 1);
        QCOMPARE(listed(a1C_, hub1_).value("channelCount").toInt(), 1);
        QCOMPARE(adminPage(*adminB_).value("taking").toArray().size(), 1);

        // On the host, its members see it with hostFp "".
        QCOMPARE(listed(a1C_, hub1_).value("hostFp").toString(), QString());
    }

    void membersJoinWithCardsTheirServersSigned() {
        REQUIRE_ALL();
        QVERIFY(!hub1_.isEmpty());

        // At home on the host, and from B and C.
        QVERIFY(joinAndWait(ownerC_, QString(), hub1_));
        QVERIFY(joinAndWait(a1C_, QString(), hub1_));
        Frame f = ask(b1C_, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hexA_}, {"hub", hub1_} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("queued"));
        QVERIFY(waitUntil([&] { return listed(b1C_, hub1_).value("joined").toBool(); }));
        QVERIFY(joinAndWait(c1C_, hexA_, hub1_));

        // Channels come with a joined hub; the lobby is there.
        lobby_ = channelNamed(listed(b1C_, hub1_), QStringLiteral("lobby"));
        QVERIFY(lobby_.size() == 32);

        // The members list, from B: four, each card signed by its own server; C only as the host vouches for it.
        f = ask(b1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"offset", 0}, {"limit", 50} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("total").toInt(), 4);
        QHash<QString, QJsonObject> servers;
        for (const QJsonValue& v : f.payload.value("servers").toArray()) servers.insert(v.toObject().value("fp").toString(), v.toObject());
        QVERIFY(servers.value(hexA_).value("host").toBool());
        QVERIFY(!servers.value(hexA_).value("viaHost").toBool());
        QVERIFY(!servers.value(hexB_).value("viaHost").toBool());
        QVERIFY(servers.value(hexC_).value("viaHost").toBool());
        const QByteArray cKeyViaHost = QByteArray::fromBase64(servers.value(hexC_).value("serverKey").toString().toLatin1());
        QCOMPARE(cKeyViaHost, keyC_);
        const QJsonArray admins = f.payload.value("admins").toArray();
        QCOMPARE(admins.size(), 1);
        QCOMPARE(admins.first().toObject().value("userId").toString(), ownerId_);

        int checked = 0;
        for (const QJsonValue& v : f.payload.value("members").toArray()) {
            const QJsonObject card = v.toObject();
            const QString fp = card.value("fp").toString();
            const QByteArray key = fp == hexA_ ? keyA_ : fp == hexB_ ? keyB_ : cKeyViaHost;
            QVERIFY2(cardValid(card, keyA_, hub1_, key), qPrintable(describe(card)));
            QVERIFY(!cardValid(card, keyA_, hub1_, keyA_ == key ? keyB_ : keyA_));
            if (card.value("userId").toString() == b1_.userId) {
                QCOMPARE(card.value("signPub").toString(), b64(b1_.signPub));
                QCOMPARE(card.value("displayName").toString(), QStringLiteral("Bee One"));
                QVERIFY(!card.value("avatarHash").toString().isEmpty());
            }
            ++checked;
        }
        QCOMPARE(checked, 4);

        // A member not joined gets NOT_MEMBER; a hub that is not there, NOT_FOUND.
        QCOMPARE(ask(b2C_, Magic::HubHistory, Magic::HubHistoryResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"channel", lobby_}, {"limit", 5} })
                     .payload.value("error").toString(), QStringLiteral("NOT_MEMBER"));
        QCOMPARE(ask(b1C_, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hexA_}, {"hub", randomId()} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
    }

    void postsEditsDeletesAndReactionsReachEveryone() {
        REQUIRE_ALL();
        QVERIFY(!lobby_.isEmpty());
        for (auto* c : { &a1C_, &b1C_, &c1C_ }) c->forget();

        // b1 posts from B: queued, then stored; a1 (on the host) and c1 (on C) get the event, with the card.
        const QString postId = randomId();
        QString opId;
        Frame f = ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", postId, QStringLiteral("hello hub"), &opId));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("queued"));
        Frame state;
        QVERIFY(awaitWhere(b1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &state));
        QCOMPARE(state.payload.value("state").toString(), QStringLiteral("stored"));
        QVERIFY(state.payload.value("seq").toInt() >= 1);

        for (ProtocolClient* viewer : { &a1C_, &c1C_ }) {
            Frame event;
            QVERIFY(awaitWhere(*viewer, Magic::HubEvent, [&](const QJsonObject& o) {
                return o.value("kind").toString() == QLatin1String("post") && o.value("post").toObject().value("postId").toString() == postId;
            }, &event));
            QCOMPARE(event.payload.value("hostFp").toString(), viewer == &a1C_ ? QString() : hexA_);
            const QJsonObject card = event.payload.value("card").toObject();
            QVERIFY(cardValid(card, keyA_, hub1_, keyB_));
            QVERIFY(postValid(event.payload.value("post").toObject(), card, keyA_, hub1_, lobby_, keyB_));
        }

        // a1 posts at home: stored at once, with its seq.
        const QString localPost = randomId();
        f = ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, lobby_, "post", localPost, QStringLiteral("from the host")));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("stored"));

        // c1 reads the history from C: both posts, each verifying against the cards it came with.
        Frame page;
        const QJsonArray posts = history(c1C_, hexA_, hub1_, lobby_, 50, 0, &page);
        QVERIFY2(page.status == 0, qPrintable(describe(page.payload)));
        QHash<QString, QJsonObject> cards;
        for (const QJsonValue& v : page.payload.value("cards").toArray()) cards.insert(v.toObject().value("userId").toString(), v.toObject());
        const QJsonObject theirs = postWithId(posts, postId);
        const QJsonObject ours = postWithId(posts, localPost);
        QCOMPARE(theirs.value("text").toString(), QStringLiteral("hello hub"));
        QVERIFY(postValid(theirs, cards.value(b1_.userId), keyA_, hub1_, lobby_, keyB_));
        QVERIFY(postValid(ours, cards.value(a1_.userId), keyA_, hub1_, lobby_, keyA_));
        QVERIFY(ours.value("seq").toInt() > theirs.value("seq").toInt());

        // b1 edits: everyone sees the edit.
        f = ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "edit", postId, QStringLiteral("hello again")));
        QVERIFY(f.status == 0);
        Frame event;
        QVERIFY(awaitWhere(a1C_, Magic::HubEvent, [&](const QJsonObject& o) {
            return o.value("kind").toString() == QLatin1String("edit") && o.value("post").toObject().value("edit").toObject().value("text").toString()
                == QLatin1String("hello again");
        }, &event));

        // c1 reacts: b1 sees the count and who; then takes it back.
        const QString thumbs = QString::fromUtf8("\xf0\x9f\x91\x8d");
        f = ask(c1C_, Magic::HubOp, Magic::HubOpResponse, act(c1_, keyA_, keyC_, hexA_, hub1_, lobby_, "react", postId, thumbs));
        QVERIFY(f.status == 0);
        QVERIFY(awaitWhere(b1C_, Magic::HubEvent, [&](const QJsonObject& o) {
            const QJsonArray r = o.value("post").toObject().value("reactions").toArray();
            return o.value("kind").toString() == QLatin1String("react") && o.value("on").toBool() && r.size() == 1
                && r.first().toObject().value("count").toInt() == 1 && o.value("actor").toObject().value("userId").toString() == c1_.userId;
        }, &event));
        // On the host, a1's own view marks nothing mine; c1's history marks it mine for c1.
        QVERIFY(waitUntil([&] {
            const QJsonArray r = postWithId(history(c1C_, hexA_, hub1_, lobby_), postId).value("reactions").toArray();
            return r.size() == 1 && r.first().toObject().value("mine").toBool();
        }));
        QVERIFY(!postWithId(history(a1C_, QString(), hub1_, lobby_), postId).value("reactions").toArray().first().toObject().value("mine").toBool());
        // Over the link, mine is the asking member's own: false for b1, who did not react.
        const QJsonArray seenByB = postWithId(history(b1C_, hexA_, hub1_, lobby_), postId).value("reactions").toArray();
        QVERIFY(seenByB.size() == 1 && seenByB.first().toObject().value("count").toInt() == 1 && !seenByB.first().toObject().value("mine").toBool());
        f = ask(c1C_, Magic::HubOp, Magic::HubOpResponse, act(c1_, keyA_, keyC_, hexA_, hub1_, lobby_, "unreact", postId, thumbs));
        QVERIFY(f.status == 0);
        QVERIFY(awaitWhere(b1C_, Magic::HubEvent, [&](const QJsonObject& o) {
            return o.value("kind").toString() == QLatin1String("react") && !o.value("on").toBool()
                && o.value("post").toObject().value("reactions").toArray().isEmpty();
        }, &event));

        // Nobody edits or deletes another's post; b1 deletes its own: only del is left.
        QString refusedOp;
        f = ask(c1C_, Magic::HubOp, Magic::HubOpResponse, act(c1_, keyA_, keyC_, hexA_, hub1_, lobby_, "delete", postId, QString(), &refusedOp));
        QVERIFY(f.status == 0);
        QVERIFY(awaitWhere(c1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == refusedOp; }, &state));
        QCOMPARE(state.payload.value("state").toString(), QStringLiteral("refused"));
        QCOMPARE(state.payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        f = ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "delete", postId));
        QVERIFY(f.status == 0);
        QVERIFY(awaitWhere(c1C_, Magic::HubEvent, [&](const QJsonObject& o) {
            return o.value("kind").toString() == QLatin1String("delete") && o.value("post").toObject().value("postId").toString() == postId;
        }, &event));
        const QJsonObject gone = event.payload.value("post").toObject();
        QVERIFY(gone.contains("del"));
        QVERIFY(!gone.contains("text"));

        // A forged act from a member's own client never leaves its server.
        QJsonObject forged = act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", randomId(), QStringLiteral("forged"));
        forged.insert("sig", b64(QByteArray(64, '\x07')));
        QCOMPARE(ask(b1C_, Magic::HubOp, Magic::HubOpResponse, forged).payload.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
        forged = act(a1_, keyA_, keyA_, QString(), hub1_, lobby_, "post", randomId(), QStringLiteral("forged"));
        forged.insert("sig", b64(QByteArray(64, '\x07')));
        QCOMPARE(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, forged).payload.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
        QJsonObject longOne = act(a1_, keyA_, keyA_, QString(), hub1_, lobby_, "post", randomId(), QString(4001, QLatin1Char('x')));
        QCOMPARE(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, longOne).payload.value("error").toString(), QStringLiteral("TOO_LONG"));
    }

    void announcementChannelsTakeTheHubAdminOnly() {
        REQUIRE_ALL();

        Frame f = ask(*adminA_, Magic::HubChannel, Magic::HubChannelResponse, { {"hub", hub1_}, {"op", "add"}, {"name", "news"}, {"type", "announcement"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        news_ = f.payload.value("channel").toString();
        QVERIFY(waitUntil([&] { return !channelNamed(listed(b1C_, hub1_), QStringLiteral("news")).isEmpty(); }));

        QString opId;
        f = ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, news_, "post", randomId(), QStringLiteral("hi"), &opId));
        QVERIFY(f.status == 0);
        Frame state;
        QVERIFY(awaitWhere(b1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &state));
        QCOMPARE(state.payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, news_, "post", randomId(), QStringLiteral("hi")))
                     .payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        f = ask(ownerC_, Magic::HubOp, Magic::HubOpResponse, act(owner_, keyA_, keyA_, QString(), hub1_, news_, "post", randomId(), QStringLiteral("news")));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("stored"));
    }

    void aNewSigningKeyGetsANewCardAndNoStrike() {
        REQUIRE_ALL();

        // b4 joins from B and posts under its first key.
        QVERIFY(joinAndWait(b4C_, hexA_, hub1_));
        b4C_.forget();
        QString opId;
        QVERIFY(ask(b4C_, Magic::HubOp, Magic::HubOpResponse, act(b4_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", randomId(), QStringLiteral("first key"), &opId))
                    .status == 0);
        QVERIFY(awaitWhere(b4C_, Magic::HubOpState, [&](const QJsonObject& o) {
            return o.value("opId").toString() == opId && o.value("state").toString() == QLatin1String("stored");
        }, nullptr, 30000));

        // It starts over with new DM identity keys: B sends the host a new card on its own.
        const QByteArray oldPriv = b4_.signPriv;
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), priv(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        b4C_.send(Magic::DmKeyUpload, { {"publicKey", DmSide::randomHex(crypto_scalarmult_BYTES)}, {"signPublicKey", b64(pub)}, {"reset", true} });
        Frame hello;
        QVERIFY(b4C_.await(Magic::DeviceHelloResponse, &hello) && hello.status == 0);
        b4_.signPub = pub;
        b4_.signPriv = priv;

        // An act under the old key never leaves B; one under the new key is stored, and the link is not struck.
        Account stale = b4_;
        stale.signPriv = oldPriv;
        QCOMPARE(ask(b4C_, Magic::HubOp, Magic::HubOpResponse, act(stale, keyA_, keyB_, hexA_, hub1_, lobby_, "post", randomId(), QStringLiteral("old")))
                     .payload.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
        for (int i = 0; i < 6; ++i) {
            b4C_.forget();
            QVERIFY(ask(b4C_, Magic::HubOp, Magic::HubOpResponse,
                        act(b4_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", randomId(), QStringLiteral("new key %1").arg(i), &opId)).status == 0);
            Frame state;
            QVERIFY(awaitWhere(b4C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &state, 30000));
            QVERIFY2(state.payload.value("state").toString() == QLatin1String("stored"), qPrintable(describe(state.payload)));
        }
        QCOMPARE(linkNamed(plexusPage(*adminA_), QStringLiteral("kestrel")).value("state").toString(), QStringLiteral("up"));

        // The host holds the new card; a join again finds nothing to send.
        QVERIFY(waitUntil([&] {
            const Frame m = ask(c1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"offset", 0}, {"limit", 50} });
            for (const QJsonValue& v : m.payload.value("members").toArray())
                if (v.toObject().value("userId").toString() == b4_.userId) return v.toObject().value("signPub").toString() == b64(pub);
            return false;
        }));
        QCOMPARE(ask(b4C_, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hexA_}, {"hub", hub1_} }).payload.value("status").toString(),
                 QStringLiteral("joined"));

        // History carries, for each post, the card whose key signed it: the first post still verifies under the old card.
        Frame page;
        const QJsonArray posts = history(c1C_, hexA_, hub1_, lobby_, 50, 0, &page);
        int checked = 0;
        for (const QJsonValue& v : posts) {
            const QJsonObject post = v.toObject();
            if (post.value("author").toObject().value("userId").toString() != b4_.userId) continue;
            bool verifies = false;
            for (const QJsonValue& c : page.payload.value("cards").toArray())
                if (c.toObject().value("userId").toString() == b4_.userId && cardValid(c.toObject(), keyA_, hub1_, keyB_)
                    && postValid(post, c.toObject(), keyA_, hub1_, lobby_, keyB_))
                    verifies = true;
            QVERIFY2(verifies, qPrintable(describe(post)));
            ++checked;
        }
        QCOMPARE(checked, 7);
    }

    void historyComesInPages() {
        REQUIRE_ALL();
        Frame f = ask(*adminA_, Magic::HubChannel, Magic::HubChannelResponse, { {"hub", hub1_}, {"op", "add"}, {"name", "pages"} });
        QVERIFY(f.status == 0);
        pages_ = f.payload.value("channel").toString();
        QVERIFY(joinAndWait(a3C_, QString(), hub1_));
        for (int i = 1; i <= 7; ++i)
            QVERIFY(ask(a3C_, Magic::HubOp, Magic::HubOpResponse,
                        act(a3_, keyA_, keyA_, QString(), hub1_, pages_, "post", randomId(), QStringLiteral("page %1").arg(i))).status == 0);

        // b1 reads from B, three at a time, newest first.
        Frame page;
        QJsonArray posts = history(b1C_, hexA_, hub1_, pages_, 3, 0, &page);
        QCOMPARE(posts.size(), 3);
        QVERIFY(page.payload.value("more").toBool());
        QCOMPARE(posts.at(0).toObject().value("text").toString(), QStringLiteral("page 7"));
        QCOMPARE(posts.at(2).toObject().value("text").toString(), QStringLiteral("page 5"));
        posts = history(b1C_, hexA_, hub1_, pages_, 3, posts.at(2).toObject().value("seq").toInteger(), &page);
        QCOMPARE(posts.size(), 3);
        QCOMPARE(posts.at(0).toObject().value("text").toString(), QStringLiteral("page 4"));
        posts = history(b1C_, hexA_, hub1_, pages_, 3, posts.at(2).toObject().value("seq").toInteger(), &page);
        QCOMPARE(posts.size(), 1);
        QVERIFY(!page.payload.value("more").toBool());
        QCOMPARE(posts.at(0).toObject().value("text").toString(), QStringLiteral("page 1"));
        QCOMPARE(ask(b1C_, Magic::HubHistory, Magic::HubHistoryResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"channel", pages_}, {"limit", 51} })
                     .payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
    }

    void theHostLimitsEachMembersActs() {
        REQUIRE_ALL();
        QVERIFY(joinAndWait(a2C_, QString(), hub1_));
        QString last;
        int stored = 0;
        for (int i = 0; i < 12; ++i) {
            const Frame f = ask(a2C_, Magic::HubOp, Magic::HubOpResponse,
                                act(a2_, keyA_, keyA_, QString(), hub1_, pages_, "post", randomId(), QStringLiteral("burst %1").arg(i)));
            if (f.status == 0) ++stored;
            else last = f.payload.value("error").toString();
        }
        QCOMPARE(stored, 10);
        QCOMPARE(last, QStringLiteral("RATE_LIMITED"));
    }

    void replaysAreRefusedAndADeletedPostKeepsNoReactions() {
        REQUIRE_ALL();
        const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
        const QString postId = randomId();
        QVERIFY(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "post", postId, QStringLiteral("v0"), nullptr, t0))
                    .status == 0);

        // Edits: only newer than the post and the edit before; the same edit again is stored already.
        const QJsonObject second = act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "edit", postId, QStringLiteral("v2"), nullptr, t0 + 2000);
        QVERIFY(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, second).status == 0);
        QCOMPARE(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "edit", postId, QStringLiteral("v1"), nullptr, t0 + 1000))
                     .payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QCOMPARE(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "edit", postId, QStringLiteral("v2b"), nullptr, t0 + 2000))
                     .payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QJsonObject again = second;
        again.insert("opId", randomId());
        QVERIFY(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, again).status == 0);
        QCOMPARE(postWithId(history(a1C_, QString(), hub1_, pages_), postId).value("edit").toObject().value("text").toString(), QStringLiteral("v2"));

        // Reactions: the last word per emoji wins by time; an older one is a replay.
        const QString heart = QString::fromUtf8("\xe2\x9d\xa4");
        const qint64 t1 = QDateTime::currentMSecsSinceEpoch();
        const QJsonObject react = act(owner_, keyA_, keyA_, QString(), hub1_, pages_, "react", postId, heart, nullptr, t1);
        const Frame reacted = ask(ownerC_, Magic::HubOp, Magic::HubOpResponse, react);
        QVERIFY2(reacted.status == 0, qPrintable(describe(reacted.payload)));
        QCOMPARE(ask(ownerC_, Magic::HubOp, Magic::HubOpResponse, act(owner_, keyA_, keyA_, QString(), hub1_, pages_, "unreact", postId, heart, nullptr, t1 - 500))
                     .payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QVERIFY(ask(ownerC_, Magic::HubOp, Magic::HubOpResponse, act(owner_, keyA_, keyA_, QString(), hub1_, pages_, "unreact", postId, heart, nullptr, t1 + 500))
                    .status == 0);
        QJsonObject replayed = react;
        replayed.insert("opId", randomId());
        QCOMPARE(ask(ownerC_, Magic::HubOp, Magic::HubOpResponse, replayed).payload.value("error").toString(), QStringLiteral("NOT_ALLOWED"));
        QVERIFY(postWithId(history(a1C_, QString(), hub1_, pages_), postId).value("reactions").toArray().isEmpty());

        // A deleted post keeps no reactions, not even the taken-back ones.
        QVERIFY(ask(ownerC_, Magic::HubOp, Magic::HubOpResponse, act(owner_, keyA_, keyA_, QString(), hub1_, pages_, "react", postId, heart, nullptr, t1 + 1000))
                    .status == 0);
        const QString filter = QStringLiteral("{postId: \"%1\"}").arg(postId);
        QVERIFY(server_.mongoCount(QStringLiteral("hub_reactions"), filter) >= 1);
        QVERIFY(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "delete", postId)).status == 0);
        QCOMPARE(server_.mongoCount(QStringLiteral("hub_reactions"), filter), qint64(0));
    }

    void aPostTakesTwentyEmojiAndMoreOfThoseItHas() {
        REQUIRE_ALL();
        const QString postId = randomId();
        QVERIFY(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "post", postId, QStringLiteral("react away")))
                    .status == 0);

        // A reaction as the host answers it, waiting out the per-member limit.
        const auto react = [&](ProtocolClient& c, const Account& who, const QString& emoji) {
            for (int attempt = 0; attempt < 15; ++attempt) {
                const Frame f = ask(c, Magic::HubOp, Magic::HubOpResponse, act(who, keyA_, keyA_, QString(), hub1_, pages_, "react", postId, emoji));
                if (f.payload.value("error").toString() != QLatin1String("RATE_LIMITED")) return f.status == 0 ? QString() : f.payload.value("error").toString();
                QTest::qWait(1100);
            }
            return QStringLiteral("RATE_LIMITED");
        };

        // Twenty different ones from two members.
        for (int i = 1; i <= 20; ++i)
            QCOMPARE(react(i <= 10 ? a1C_ : a2C_, i <= 10 ? a1_ : a2_, QStringLiteral("e%1").arg(i)), QString());

        // At the cap: one already there is taken from a third member, a new one is not.
        QCOMPARE(react(ownerC_, owner_, QStringLiteral("e5")), QString());
        QCOMPARE(react(ownerC_, owner_, QStringLiteral("e21")), QStringLiteral("NOT_ALLOWED"));
        const QJsonArray reactions = postWithId(history(a1C_, QString(), hub1_, pages_), postId).value("reactions").toArray();
        QCOMPARE(reactions.size(), 20);

        QVERIFY(ask(a1C_, Magic::HubOp, Magic::HubOpResponse, act(a1_, keyA_, keyA_, QString(), hub1_, pages_, "delete", postId)).status == 0);
    }

    void membersPagesAndPictures() {
        REQUIRE_ALL();

        // From C, two at a time: six joined so far.
        Frame f = ask(c1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"offset", 0}, {"limit", 2} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("total").toInt(), 7);
        QCOMPARE(f.payload.value("members").toArray().size(), 2);
        f = ask(c1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"offset", 4}, {"limit", 2} });
        QCOMPARE(f.payload.value("members").toArray().size(), 2);

        // B is a server C knows only through the host.
        QJsonObject card;
        f = ask(c1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"offset", 0}, {"limit", 50} });
        for (const QJsonValue& v : f.payload.value("servers").toArray())
            if (v.toObject().value("fp").toString() == hexB_) QVERIFY(v.toObject().value("viaHost").toBool());
        for (const QJsonValue& v : f.payload.value("members").toArray())
            if (v.toObject().value("userId").toString() == b1_.userId) card = v.toObject();
        QVERIFY(!card.isEmpty());

        // b1's picture, rebuilt by the host, from C (over the link) and from A (at home).
        const QString hash = card.value("avatarHash").toString();
        f = ask(c1C_, Magic::HubAvatar, Magic::HubAvatarResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"fp", hexB_}, {"userId", b1_.userId}, {"hash", hash} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const QByteArray png = QByteArray::fromBase64(f.payload.value("data").toString().toLatin1());
        QVERIFY(png.startsWith("\x89PNG"));
        f = ask(a1C_, Magic::HubAvatar, Magic::HubAvatarResponse, { {"hostFp", QString()}, {"hub", hub1_}, {"fp", hexB_}, {"userId", b1_.userId}, {"hash", hash} });
        QVERIFY(f.status == 0);
        QCOMPARE(QByteArray::fromBase64(f.payload.value("data").toString().toLatin1()), png);
        QCOMPARE(ask(c1C_, Magic::HubAvatar, Magic::HubAvatarResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"fp", hexB_}, {"userId", b1_.userId}, {"hash", "nope"} })
                     .payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
    }

    void hubsMembersAndServersHaveTheirLimits() {
        REQUIRE_ALL();

        // The seventh member joins; the eighth, from B, is refused by the host, and one at home at once.
        QVERIFY(joinAndWait(b3C_, hexA_, hub1_));
        Frame f = ask(b2C_, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", hexA_}, {"hub", hub1_} });
        QVERIFY(f.status == 0);
        QVERIFY(waitUntil([&] {
            const QJsonObject e = listed(b2C_, hub1_);
            return !e.value("joined").toBool() && !e.value("joining").toBool();
        }));
        Account a4;
        ProtocolClient a4C;
        QString why;
        QVERIFY2(member(*sideA_, QStringLiteral("afour"), a4, a4C, &why), qPrintable(why));
        QCOMPARE(ask(a4C, Magic::HubJoin, Magic::HubJoinResponse, { {"hostFp", QString()}, {"hub", hub1_} }).payload.value("error").toString(),
                 QStringLiteral("HUB_FULL"));

        // Two hubs hosted at most.
        f = newHub(*adminA_, QStringLiteral("Second Hub"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        hub2_ = f.payload.value("hub").toString();
        QCOMPARE(newHub(*adminA_, QStringLiteral("Third Hub")).payload.value("error").toString(), QStringLiteral("HUBS_FULL"));

        // B takes part in the second one too (for the case of two hubs on one host).
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub2_}, {"alias", "kestrel"} }).status == 0);
        QVERIFY(waitUntil([&] {
            for (const QJsonValue& v : adminPage(*adminB_).value("invites").toArray())
                if (v.toObject().value("hub").toString() == hub2_) return true;
            return false;
        }));
        QVERIFY(ask(*adminB_, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub2_}, {"accept", true} }).status == 0);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub2_), hexB_) == QLatin1String("member"); }));
    }

    void aForgedCardOrActIsRefusedAndStrikesTheLink() {
        REQUIRE_ALL();
        QVERIFY(!hub2_.isEmpty());

        // A played server with hub/v1, linked with A.
        FakeLinkPeer heron;
        heron.setFeatures({ QStringLiteral("link/v1"), QStringLiteral("hub/v1") });
        QString why;
        QVERIFY(addLink(*adminA_, QStringLiteral("heron"), QStringLiteral("127.0.0.1:9"), heron.fingerprint()).status == 0);
        QVERIFY2(heron.open(server_.port(), &why) && heron.hello(&why), qPrintable(why));
        QVERIFY(waitState(*adminA_, QStringLiteral("heron"), QStringLiteral("up"), 10000));
        const QString hexH = fpOf(heron.publicKey());

        // The first hub has its three servers already; the second takes it.
        QCOMPARE(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub1_}, {"alias", "heron"} }).payload.value("error").toString(),
                 QStringLiteral("SERVERS_FULL"));
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub2_}, {"alias", "heron"} }).status == 0);
        FakeLinkPeer::ReceivedItem item;
        QVERIFY(heron.awaitItem(QStringLiteral("hub/invite"), &item));
        quint64 seq = 1;
        heron.sendItem(seq++, QStringLiteral("hub/answer"), itemBody({ {"hub", hub2_}, {"accept", true} }), true);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub2_), hexH) == QLatin1String("member"); }));

        // A card the played server signed with another key: refused, struck (1).
        const auto card = [&](const QByteArray& secret, const QByteArray& signerKey) {
            QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), sec(crypto_sign_SECRETKEYBYTES, '\0');
            crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(sec.data()));
            const qint64 issued = QDateTime::currentMSecsSinceEpoch();
            const QByteArray message = synapsys::network::hubMemberMessage(keyA_, hub2_.toLatin1(), signerKey, 777, "heronuser", "Heron", "", pub,
                                                                           issued);
            const QByteArray sig = secret.isEmpty() ? heron.signAsServer(message) : signWith(secret, message);
            return QJsonObject{ {"fp", hexH}, {"userId", "777"}, {"username", "heronuser"}, {"displayName", "Heron"}, {"avatarHash", ""},
                                {"signPub", b64(pub)}, {"issuedAt", static_cast<double>(issued)}, {"cardSig", b64(sig)} };
        };
        QByteArray otherPub(crypto_sign_PUBLICKEYBYTES, '\0'), otherSec(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(otherPub.data()), reinterpret_cast<unsigned char*>(otherSec.data()));
        heron.sendItem(seq++, QStringLiteral("hub/join"), itemBody({ {"hub", hub2_}, {"card", card(otherSec, heron.publicKey())} }));
        FakeLinkPeer::ReceivedItem joined;
        QVERIFY(heron.awaitItem(QStringLiteral("hub/joined"), &joined));
        QCOMPARE(QJsonDocument::fromJson(joined.body).object().value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
        QVERIFY(!QJsonDocument::fromJson(joined.body).object().value("ok").toBool());

        // A card it signed itself: joined.
        heron.sendItem(seq++, QStringLiteral("hub/join"), itemBody({ {"hub", hub2_}, {"card", card(QByteArray(), heron.publicKey())} }));
        joined = {};
        QVERIFY(heron.awaitItem(QStringLiteral("hub/joined"), &joined));
        QVERIFY2(QJsonDocument::fromJson(joined.body).object().value("ok").toBool(), joined.body.constData());

        // Forged acts: refused BAD_SIGNATURE (struck 2..5); the fifth strike pauses the link.
        const QString lobby2 = channelNamed(QJsonObject{ {"channels", hostedNamed(adminPage(*adminA_), hub2_).value("channels")} }, QStringLiteral("lobby"));
        QVERIFY(!lobby2.isEmpty());
        for (int i = 0; i < 4 && heron.connected(); ++i) {
            const QString opId = randomId();
            heron.sendItem(seq++, QStringLiteral("hub/op"), itemBody({ {"hub", hub2_}, {"opId", opId}, {"userId", "777"}, {"op", "post"},
                                                                       {"channel", lobby2}, {"postId", randomId()},
                                                                       {"time", static_cast<double>(QDateTime::currentMSecsSinceEpoch())},
                                                                       {"text", "forged"}, {"sig", b64(QByteArray(64, '\x09'))} }));
            if (i == 0) {
                FakeLinkPeer::ReceivedItem refused;
                QVERIFY(heron.awaitItem(QStringLiteral("hub/opstate"), &refused));
                const QJsonObject o = QJsonDocument::fromJson(refused.body).object();
                QCOMPARE(o.value("opId").toString(), opId);
                QCOMPARE(o.value("state").toString(), QStringLiteral("refused"));
                QCOMPARE(o.value("error").toString(), QStringLiteral("BAD_SIGNATURE"));
            } else {
                heron.service(400);
            }
        }
        QVERIFY(waitState(*adminA_, QStringLiteral("heron"), QStringLiteral("paused"), 15000));
        QVERIFY(heron.awaitDisconnect(8000));
    }

    void withTheHostOfflineAnActWaitsAndIsStoredWhenItIsBack() {
        REQUIRE_ALL();

        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), true).status == 0);
        QVERIFY(waitUntil([&] { return !listed(b1C_, hub1_).value("up").toBool(); }));
        QVERIFY(listed(b1C_, hub1_).value("since").toDouble() > 0);
        QCOMPARE(ask(b1C_, Magic::HubHistory, Magic::HubHistoryResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"channel", lobby_}, {"limit", 5} })
                     .payload.value("error").toString(), QStringLiteral("HOST_OFFLINE"));

        b1C_.forget();
        QString opId;
        const QString postId = randomId();
        Frame f = ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", postId, QStringLiteral("while away"), &opId));
        QCOMPARE(f.payload.value("status").toString(), QStringLiteral("queued"));
        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), false).status == 0);
        Frame state;
        QVERIFY(awaitWhere(b1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &state, 40000));
        QCOMPARE(state.payload.value("state").toString(), QStringLiteral("stored"));
        QVERIFY(waitUntil([&] { return listed(b1C_, hub1_).value("up").toBool(); }));
        QCOMPARE(postWithId(history(a1C_, QString(), hub1_, lobby_), postId).value("text").toString(), QStringLiteral("while away"));
    }

    void anUnsentActNeverReachesTheHost() {
        REQUIRE_ALL();

        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), true).status == 0);
        QVERIFY(waitUntil([&] { return !listed(b1C_, hub1_).value("up").toBool(); }));
        b1C_.forget();
        QString opId;
        const QString postId = randomId();
        QVERIFY(ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", postId, QStringLiteral("never"), &opId))
                    .payload.value("status").toString() == QLatin1String("queued"));

        // While it waits, its words are not readable in B's database.
        const QList<QVariantList> rows = b_.fixture().query(QStringLiteral("SELECT body FROM plexus_queue WHERE kind = 'hub/op'"));
        QVERIFY(!rows.isEmpty());
        for (const QVariantList& r : rows) QVERIFY(!r.value(0).toByteArray().contains("never"));

        Frame f = ask(b1C_, Magic::HubUnsend, Magic::HubUnsendResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"opId", opId} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(ask(b1C_, Magic::HubUnsend, Magic::HubUnsendResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"opId", opId} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));
        // Another member's waiting act is not theirs to unsend.
        QString othersOp;
        QVERIFY(ask(b3C_, Magic::HubOp, Magic::HubOpResponse, act(b3_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", randomId(), QStringLiteral("b3"), &othersOp))
                    .status == 0);
        QCOMPARE(ask(b1C_, Magic::HubUnsend, Magic::HubUnsendResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"opId", othersOp} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));

        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), false).status == 0);
        QVERIFY(awaitWhere(b3C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == othersOp; }, nullptr, 40000));
        QVERIFY(!awaitWhere(b1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, nullptr, 2000));
        QVERIFY(postWithId(history(a1C_, QString(), hub1_, lobby_), postId).isEmpty());
    }

    void anActThatWaitedItsWholeLifeIsToldExpired() {
        REQUIRE_ALL();

        QVERIFY(ask(*adminB_, kTestHubTtl, kTestHubTtlResponse, { {"ttlSeconds", 2} }).status == 0);
        const auto restore = qScopeGuard([&] {
            ask(*adminB_, kTestHubTtl, kTestHubTtlResponse, { {"ttlSeconds", 0} });
            pause(*adminB_, QStringLiteral("syntagma"), false);
        });
        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), true).status == 0);
        QVERIFY(waitUntil([&] { return !listed(b1C_, hub1_).value("up").toBool(); }));
        b1C_.forget();
        QString opId;
        QVERIFY(ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", randomId(), QStringLiteral("too late"), &opId))
                    .payload.value("status").toString() == QLatin1String("queued"));
        Frame state;
        QVERIFY(awaitWhere(b1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, &state, 30000));
        QCOMPARE(state.payload.value("state").toString(), QStringLiteral("expired"));
    }

    void aWaitingHubInfoIsReplacedNotQueuedAgain() {
        REQUIRE_ALL();
        QVERIFY(waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")));
        const QString infoRows = QStringLiteral("SELECT COUNT(*) FROM plexus_queue q JOIN plexus_links l ON l.link_id = q.link_id "
                                                "WHERE l.alias = 'kestrel' AND q.kind = 'hub/info'");
        const auto infos = [&] { return server_.query(infoRows).value(0).value(0).toInt(); };
        QVERIFY(waitUntil([&] { return infos() == 0; }));

        // With B away, three changes of the hub's channels leave one hub/info waiting for it, the last.
        QVERIFY(pause(*adminA_, QStringLiteral("kestrel"), true).status == 0);
        const auto restore = qScopeGuard([&] { pause(*adminA_, QStringLiteral("kestrel"), false); });
        Frame f = ask(*adminA_, Magic::HubChannel, Magic::HubChannelResponse, { {"hub", hub1_}, {"op", "add"}, {"name", "info-0"} });
        QVERIFY(f.status == 0);
        const QString channel = f.payload.value("channel").toString();
        for (int i = 1; i <= 3; ++i) {
            QThread::msleep(2600);
            QVERIFY(ask(*adminA_, Magic::HubChannel, Magic::HubChannelResponse,
                        { {"hub", hub1_}, {"op", "rename"}, {"channel", channel}, {"name", QStringLiteral("info-%1").arg(i)} }).status == 0);
        }
        QThread::msleep(2600);
        QCOMPARE(infos(), 1);

        QVERIFY(pause(*adminA_, QStringLiteral("kestrel"), false).status == 0);
        QVERIFY(waitUntil([&] { return !channelNamed(listed(b1C_, hub1_), QStringLiteral("info-3")).isEmpty(); }, 30000));
    }

    void leavingOneHubKeepsWhatWaitsForAnother() {
        REQUIRE_ALL();
        QVERIFY(waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")));
        QVERIFY(joinAndWait(b1C_, hexA_, hub2_));
        const QString lobby2 = channelNamed(listed(b1C_, hub2_), QStringLiteral("lobby"));
        QVERIFY(!lobby2.isEmpty());

        // Two acts wait, one for each hub on the same host; leaving the second drops only its own.
        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), true).status == 0);
        QVERIFY(waitUntil([&] { return !listed(b1C_, hub1_).value("up").toBool(); }));
        b1C_.forget();
        QString first, second;
        const QString keptPost = randomId();
        QVERIFY(ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", keptPost, QStringLiteral("stays"), &first))
                    .status == 0);
        QVERIFY(ask(b1C_, Magic::HubOp, Magic::HubOpResponse, act(b1_, keyA_, keyB_, hexA_, hub2_, lobby2, "post", randomId(), QStringLiteral("goes"), &second))
                    .status == 0);
        QVERIFY(ask(b1C_, Magic::HubLeave, Magic::HubLeaveResponse, { {"hostFp", hexA_}, {"hub", hub2_} }).status == 0);
        QCOMPARE(ask(b1C_, Magic::HubUnsend, Magic::HubUnsendResponse, { {"hostFp", hexA_}, {"hub", hub2_}, {"opId", second} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));

        QVERIFY(pause(*adminB_, QStringLiteral("syntagma"), false).status == 0);
        Frame state;
        QVERIFY(awaitWhere(b1C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == first; }, &state, 40000));
        QCOMPARE(state.payload.value("state").toString(), QStringLiteral("stored"));
        QVERIFY(!postWithId(history(a1C_, QString(), hub1_, lobby_), keptPost).isEmpty());
    }

    void anAccountDeletedAtHomeLeavesTheHub() {
        REQUIRE_ALL();
        QVERIFY(waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up")));

        // b3's post is stored; then b3 deletes its account at B, taking its messages: the host takes its posts.
        QString opId;
        const QString postId = randomId();
        b3C_.forget();
        QVERIFY(ask(b3C_, Magic::HubOp, Magic::HubOpResponse, act(b3_, keyA_, keyB_, hexA_, hub1_, lobby_, "post", postId, QStringLiteral("mine"), &opId))
                    .status == 0);
        QVERIFY(awaitWhere(b3C_, Magic::HubOpState, [&](const QJsonObject& o) { return o.value("opId").toString() == opId; }, nullptr, 30000));
        QVERIFY(!postWithId(history(c1C_, hexA_, hub1_, lobby_), postId).isEmpty());

        b3C_.send(Magic::AccountDelete, { {"current", b3_.pass}, {"removeMessages", true}, {"removeMetadata", false} });
        Frame f;
        QVERIFY(b3C_.await(Magic::AccountDeleteResponse, &f) && f.status == 0);

        const auto stillThere = [&] {
            const Frame m = ask(c1C_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", hexA_}, {"hub", hub1_}, {"offset", 0}, {"limit", 50} });
            for (const QJsonValue& v : m.payload.value("members").toArray())
                if (v.toObject().value("fp").toString() == hexB_ && v.toObject().value("userId").toString() == b3_.userId) return true;
            return false;
        };
        QVERIFY(waitUntil([&] { return !stillThere(); }, 30000));
        QVERIFY(postWithId(history(c1C_, hexA_, hub1_, lobby_), postId).isEmpty());
    }

    void aServerThatWithdrawsTakesItsMembersOut() {
        REQUIRE_ALL();
        const QJsonArray before = history(a1C_, QString(), hub1_, lobby_);
        int c1Posts = 0;
        for (const QJsonValue& v : before)
            if (v.toObject().value("author").toObject().value("fp").toString() == hexC_) ++c1Posts;

        QVERIFY(ask(*adminC_, Magic::HubWithdraw, Magic::HubWithdrawResponse, { {"hostFp", hexA_}, {"hub", hub1_} }).status == 0);
        QVERIFY(listed(c1C_, hub1_).isEmpty());
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub1_), hexC_).isEmpty(); }));

        // Its members' posts stay, with their server.
        int after = 0;
        for (const QJsonValue& v : history(a1C_, QString(), hub1_, lobby_))
            if (v.toObject().value("author").toObject().value("fp").toString() == hexC_) ++after;
        QCOMPARE(after, c1Posts);
    }

    void removingAServerAndClosingAHubTellTheOthers() {
        REQUIRE_ALL();

        QVERIFY(ask(*adminA_, Magic::HubRemoveServer, Magic::HubRemoveServerResponse, { {"hub", hub1_}, {"fp", hexB_} }).status == 0);
        QVERIFY(waitUntil([&] {
            for (const QJsonValue& v : adminPage(*adminB_).value("taking").toArray())
                if (v.toObject().value("hub").toString() == hub1_) return false;
            return true;
        }));
        QVERIFY(listed(b1C_, hub1_).isEmpty());

        // Closing deletes the hub here and tells every server: C, which took part in a new one.
        QVERIFY(ask(*adminA_, Magic::HubClose, Magic::HubCloseResponse, { {"hub", hub1_} }).status == 0);
        QVERIFY(hostedNamed(adminPage(*adminA_), hub1_).isEmpty());
        QVERIFY(listed(a1C_, hub1_).isEmpty());

        Frame f = newHub(*adminA_, QStringLiteral("Short Lived"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const QString hub3 = f.payload.value("hub").toString();
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub3}, {"alias", "basalt"} }).status == 0);
        QVERIFY(waitUntil([&] { return adminPage(*adminC_).value("invites").toArray().size() == 1; }));
        QVERIFY(ask(*adminC_, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub3}, {"accept", true} }).status == 0);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub3), hexC_) == QLatin1String("member"); }));
        QVERIFY(!listed(c1C_, hub3).isEmpty());
        QVERIFY(ask(*adminA_, Magic::HubClose, Magic::HubCloseResponse, { {"hub", hub3} }).status == 0);
        QVERIFY(waitUntil([&] { return listed(c1C_, hub3).isEmpty() && adminPage(*adminC_).value("taking").toArray().isEmpty(); }));
    }

    void unlinkingWithdrawsAtBothEnds() {
        REQUIRE_ALL();

        Frame f = newHub(*adminA_, QStringLiteral("Linked Only"));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        const QString hub4 = f.payload.value("hub").toString();
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub4}, {"alias", "basalt"} }).status == 0);
        QVERIFY(waitUntil([&] { return adminPage(*adminC_).value("invites").toArray().size() == 1; }));
        QVERIFY(ask(*adminC_, Magic::HubAnswer, Magic::HubAnswerResponse, { {"hostFp", hexA_}, {"hub", hub4}, {"accept", true} }).status == 0);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub4), hexC_) == QLatin1String("member"); }));
        QVERIFY(joinAndWait(c1C_, hexA_, hub4));

        // A removes its link to C: C is out of the hub at A. C removes its link: the hub is gone at C.
        QVERIFY(ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "basalt"} }).status == 0);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub4), hexC_).isEmpty(); }));
        QVERIFY(ask(*adminC_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "syntagma"} }).status == 0);
        QVERIFY(waitUntil([&] { return adminPage(*adminC_).value("taking").toArray().isEmpty() && listed(c1C_, hub4).isEmpty(); }));
        QVERIFY(c_.fixture().query(QStringLiteral("SELECT COUNT(*) FROM plexus_hubs")).value(0).value(0).toInt() == 0);
    }

    void aServerWithANewKeyKeepsItsHubsUnderItsNewFingerprint() {
        REQUIRE_ALL();
        QVERIFY(!hub2_.isEmpty());

        // Room in the second hub: the paused played server goes.
        const QString lobby2 = channelNamed(QJsonObject{ {"channels", hostedNamed(adminPage(*adminA_), hub2_).value("channels")} }, QStringLiteral("lobby"));
        for (const QJsonValue& v : hostedNamed(adminPage(*adminA_), hub2_).value("servers").toArray()) {
            const QJsonObject s = v.toObject();
            if (s.value("state").toString() != QLatin1String("host") && s.value("fp").toString() != hexB_)
                QVERIFY(ask(*adminA_, Magic::HubRemoveServer, Magic::HubRemoveServerResponse, { {"hub", hub2_}, {"fp", s.value("fp").toString()} }).status == 0);
        }

        // A played server pinned at C's address: A's dial meets C's key, the played one comes in and proves its own.
        FakeLinkPeer osprey;
        osprey.setFeatures({ QStringLiteral("link/v1"), QStringLiteral("hub/v1") });
        QString why;
        QVERIFY(addLink(*adminA_, QStringLiteral("osprey"), addressOf(c_.port()), osprey.fingerprint()).status == 0);
        QVERIFY2(osprey.open(server_.port(), &why) && osprey.hello(&why), qPrintable(why));
        QVERIFY(waitState(*adminA_, QStringLiteral("osprey"), QStringLiteral("up"), 10000));
        const QString hexO = fpOf(osprey.publicKey());

        // It takes part in the second hub: a member joins and posts.
        QVERIFY(ask(*adminA_, Magic::HubInvite, Magic::HubInviteResponse, { {"hub", hub2_}, {"alias", "osprey"} }).status == 0);
        FakeLinkPeer::ReceivedItem item;
        QVERIFY(osprey.awaitItem(QStringLiteral("hub/invite"), &item));
        quint64 seq = 1;
        osprey.sendItem(seq++, QStringLiteral("hub/answer"), itemBody({ {"hub", hub2_}, {"accept", true} }), true);
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub2_), hexO) == QLatin1String("member"); }));
        QByteArray pub(crypto_sign_PUBLICKEYBYTES, '\0'), priv(crypto_sign_SECRETKEYBYTES, '\0');
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data()));
        const qint64 issued = QDateTime::currentMSecsSinceEpoch();
        const QByteArray cardSig = osprey.signAsServer(synapsys::network::hubMemberMessage(keyA_, hub2_.toLatin1(), osprey.publicKey(), 555,
                                                                                           "ospreyuser", "", "", pub, issued));
        osprey.sendItem(seq++, QStringLiteral("hub/join"), itemBody({ {"hub", hub2_}, {"card", QJsonObject{
            {"fp", hexO}, {"userId", "555"}, {"username", "ospreyuser"}, {"displayName", ""}, {"avatarHash", ""}, {"signPub", b64(pub)},
            {"issuedAt", static_cast<double>(issued)}, {"cardSig", b64(cardSig)} }} }));
        FakeLinkPeer::ReceivedItem joined;
        QVERIFY(osprey.awaitItem(QStringLiteral("hub/joined"), &joined));
        QVERIFY(QJsonDocument::fromJson(joined.body).object().value("ok").toBool());
        Account fake;
        fake.userId = QStringLiteral("555");
        fake.signPriv = priv;
        const QString postId = randomId();
        QJsonObject op = act(fake, keyA_, osprey.publicKey(), QString(), hub2_, lobby2, "post", postId, QStringLiteral("before the key"));
        op.remove("hostFp");
        op.insert("hub", hub2_);
        op.insert("userId", "555");
        osprey.sendItem(seq++, QStringLiteral("hub/op"), itemBody(op));
        FakeLinkPeer::ReceivedItem stored;
        QVERIFY(osprey.awaitItem(QStringLiteral("hub/opstate"), &stored));
        QCOMPARE(QJsonDocument::fromJson(stored.body).object().value("state").toString(), QStringLiteral("stored"));

        // A's operator approves the key A's dial met: the server's hubs, members, posts go under the new fingerprint.
        QJsonObject link;
        QVERIFY(waitUntil([&] {
            link = linkNamed(plexusPage(*adminA_), QStringLiteral("osprey"));
            return !link.value("pendingFingerprint").toString().isEmpty();
        }));
        QCOMPARE(hexOf(link.value("pendingFingerprint").toString()), hexC_);
        const Frame approved = ask(*adminA_, Magic::PlexusLinkApprove, Magic::PlexusLinkApproveResponse,
                                   { {"alias", "osprey"}, {"fingerprint", link.value("pendingFingerprint").toString()} });
        QVERIFY2(approved.status == 0, qPrintable(describe(approved.payload)));
        QVERIFY(waitUntil([&] { return serverState(hostedNamed(adminPage(*adminA_), hub2_), hexC_) == QLatin1String("member"); }));
        QVERIFY(serverState(hostedNamed(adminPage(*adminA_), hub2_), hexO).isEmpty());

        QVERIFY(joinAndWait(ownerC_, QString(), hub2_));
        QCOMPARE(postWithId(history(ownerC_, QString(), hub2_, lobby2), postId).value("author").toObject().value("fp").toString(), hexC_);
        const Frame m = ask(ownerC_, Magic::HubMembers, Magic::HubMembersResponse, { {"hostFp", QString()}, {"hub", hub2_}, {"offset", 0}, {"limit", 50} });
        bool moved = false;
        for (const QJsonValue& v : m.payload.value("members").toArray())
            if (v.toObject().value("userId").toString() == QLatin1String("555")) moved = v.toObject().value("fp").toString() == hexC_;
        QVERIFY(moved);
        osprey.close();
        QVERIFY(ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "osprey"} }).status == 0);
    }
};

QTEST_MAIN(TestProtocolPlexusHub)
#include "tst_protocol_plexus_hub.moc"
