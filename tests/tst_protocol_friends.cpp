/**
 * @file tst_protocol_friends.cpp
 * @brief Friends (17h) as the servers see them: ordinary DMs, a first message on a request here, friend/v1 on links.
 *
 * One part of the protocol tests, against two servers of its own: A (the part's server) and B, linked ("kestrel" on
 * A, "syntagma" on B). Nothing about friends is stored on a server: a friend request is a DM request whose first
 * message is sealed (here: on this server too, 17h), its answer and presence are sealed DM messages. What is
 * checked: both servers announce friend/v1 and members see it in PEERS (`friends`); a request to someone here
 * carries its first message to each of their devices with only that device's key, never copied to the sender's
 * other devices; a first message that does not read, is too large, rides on a device session or goes to oneself
 * drops the frame; one for a device that is away waits in its mailbox; a friend request and its answer across the
 * link ride as a request's first message and an ordinary message, unread by either server.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;

namespace {
    using Account = DmSide::Account;
}

/**
 * @class TestProtocolFriends
 * @brief Two linked servers; friend requests here and across the link.
 */
class TestProtocolFriends : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolFriends() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
    }

private:
    ExtraServer b_;
    bool extrasUp_ = false;
    QString extrasWhy_;
    std::unique_ptr<ProtocolClient> adminA_, adminB_;
    QString hexA_, hexB_;
    std::unique_ptr<DmSide> sideA_, sideB_;
    Account alice_, amy_, bob_;

#define REQUIRE_ALL()                                                                   \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (!extrasUp_) QFAIL(qPrintable(extrasWhy_));                                  \
    } while (false)

    static QString freshSeed() {
        if (sodium_init() < 0) return QString();
        QByteArray seed(32, '\0');
        randombytes_buf(seed.data(), seed.size());
        return QString::fromLatin1(seed.toBase64());
    }

    static QString addressOf(quint16 port) { return QStringLiteral("127.0.0.1:%1").arg(port); }
    static QString hexOf(const QString& formatted) { return QString(formatted).remove(QLatin1Char(':')).toLower(); }
    static QString describe(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }

    static Frame ask(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body, int timeoutMs = 15000) {
        Frame f;
        f.status = 255;
        if (!c.connected()) return f;
        c.send(magic, body);
        if (!c.await(answer, &f, timeoutMs)) f.status = 255;
        return f;
    }

    static QJsonObject page(ProtocolClient& c) {
        c.forget();
        return ask(c, MAGIC_PLEXUS_LINKS_FETCH, MAGIC_PLEXUS_LINKS_FETCH_RESPONSE, {}).payload;
    }

    static QJsonObject linkNamed(const QJsonObject& p, const QString& alias) {
        for (const QJsonValue& v : p.value("links").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    static bool waitState(ProtocolClient& c, const QString& alias, const QString& state, int timeoutMs = 60000) {
        QElapsedTimer clock;
        clock.start();
        QJsonObject link;
        do {
            link = linkNamed(page(c), alias);
            if (link.value("state").toString() == state) return true;
            QThread::msleep(300);
        } while (clock.elapsed() < timeoutMs);
        qWarning().noquote() << "link" << alias << "last seen as" << describe(link);
        return false;
    }

    static Frame add(ProtocolClient& c, const QString& alias, const QString& address, const QString& fingerprint) {
        c.forget();
        return ask(c, MAGIC_PLEXUS_LINK_ADD, MAGIC_PLEXUS_LINK_ADD_RESPONSE, { {"alias", alias}, {"address", address}, {"fingerprint", fingerprint} });
    }

    static bool awaitWhere(ProtocolClient& c, quint32 magic, const std::function<bool(const QJsonObject&)>& wanted, Frame* out,
                           int timeoutMs = 12000) {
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

    static int countWhere(ProtocolClient& c, quint32 magic, const std::function<bool(const QJsonObject&)>& wanted, int quietMs) {
        int n = 0;
        for (const Frame& f : c.collect(quietMs))
            if (f.magic == magic && wanted(f.payload)) ++n;
        return n;
    }

    static QJsonObject peerNamed(ProtocolClient& c, const QString& alias) {
        for (const QJsonValue& v : ask(c, MAGIC_PLEXUS_PEERS_FETCH, MAGIC_PLEXUS_PEERS_FETCH_RESPONSE, {}).payload.value("servers").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    /** @brief A request to one device of someone on this server; with its first message when @p first is given. */
    static QJsonObject localRequest(const QString& toUserId, const QString& toDeviceId, bool device, const QJsonObject& first = {}) {
        QJsonObject r = DmSide::remoteRequest(QString(), toUserId, toDeviceId, device, first);
        r.remove("toServer");
        return r;
    }

    /** @brief An ordinary message to someone on this server, keyed as remoteMessage() keys it (a sealed marker, as far as anyone here can tell). */
    static QJsonObject localMessage(const Account& from, const QString& fromDevice, const Account& to, const QString& bodyTag) {
        QJsonObject m = DmSide::remoteMessage(from, fromDevice, QString(), to, bodyTag);
        m.remove("toServer");
        m.remove("sendId");
        return m;
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        QHash<QString, QString> env{
            {"PLEXUS_TEST_HOOKS", "1"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "40"},
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            {"MAX_PRELOGIN_PER_ADDRESS", "30"},
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            {"QUERY_RATE_LIMIT", "100000"},
            {"CHAT_RATE_LIMIT", "200"},
        };
        env.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        if (!b_.start(env, &extrasWhy_)) {
            extrasWhy_ = QStringLiteral("the second server did not start: ") + extrasWhy_;
            return;
        }

        Frame f;
        adminA_ = std::make_unique<ProtocolClient>();
        adminB_ = std::make_unique<ProtocolClient>();
        if (!loginOwner(*adminA_, &f) || f.status != 0 || !b_.loginOwner(*adminB_, nullptr)) {
            extrasWhy_ = QStringLiteral("an owner could not log in");
            return;
        }
        for (auto* c : { adminA_.get(), adminB_.get() }) c->collect(300);

        const QString fpA = page(*adminA_).value("ownFingerprint").toString();
        const QString fpB = page(*adminB_).value("ownFingerprint").toString();
        hexA_ = hexOf(fpA);
        hexB_ = hexOf(fpB);
        const Frame addA = add(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB);
        const Frame addB = add(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA);
        if (addA.status != 0 || addB.status != 0 || !waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"))
            || !waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up"))) {
            extrasWhy_ = QStringLiteral("the link did not come up (adds %1 %2, %3 %4; fingerprints %5 %6)")
                             .arg(addA.status).arg(addB.status).arg(addA.payload.value("error").toString(), addB.payload.value("error").toString())
                             .arg(fpA.size()).arg(fpB.size());
            return;
        }

        sideA_ = std::make_unique<DmSide>(server_.port(), [this](ProtocolClient& c) {
            Frame login;
            return loginOwner(c, &login) && login.status == 0;
        });
        sideB_ = std::make_unique<DmSide>(b_.port(), [this](ProtocolClient& c) { return b_.loginOwner(c, nullptr); });
        if (!sideA_->registerAccount(QStringLiteral("alice"), &alice_) || !sideA_->registerAccount(QStringLiteral("amy"), &amy_)
            || !sideB_->registerAccount(QStringLiteral("bob"), &bob_)) {
            extrasWhy_ = QStringLiteral("the accounts could not be registered");
            return;
        }
        extrasUp_ = true;
    }

    void cleanupTestCase() {
        adminA_.reset();
        adminB_.reset();
        b_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void bothServersAnnounceFriendsOnTheLink() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob_, 0, &why), qPrintable(why));
        a0.collect(300);
        b0.collect(300);

        // Members see that the linked server understands friend requests (friend/v1 agreed on the link).
        const QJsonObject kestrel = peerNamed(a0, QStringLiteral("kestrel"));
        QVERIFY2(kestrel.value("dm").toBool() && kestrel.value("friends").toBool(), qPrintable(describe(kestrel)));
        const QJsonObject syntagma = peerNamed(b0, QStringLiteral("syntagma"));
        QVERIFY2(syntagma.value("friends").toBool(), qPrintable(describe(syntagma)));

        // The operator's page lists it among the link's features.
        const QJsonObject link = linkNamed(page(*adminA_), QStringLiteral("kestrel"));
        QVERIFY2(link.value("features").toArray().contains(QStringLiteral("friend/v1")), qPrintable(describe(link)));
    }

    void aLocalFriendRequestCarriesItsFirstMessageToEachDevice() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, a1, m0, m1;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(a1, alice_, 1, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(m0, amy_, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(m1, amy_, 1, &why), qPrintable(why));
        for (auto* c : { &a0, &a1, &m0, &m1 }) c->collect(500);

        // One request per device of amy's, each carrying the same sealed first message (the friend request).
        QString firstId;
        const QJsonObject first = DmSide::firstMessage(alice_, a0.deviceId, amy_, QStringLiteral("ZnJpZW5k"), &firstId);
        a0.send(MAGIC_DM_REQUEST, localRequest(amy_.userId, m0.deviceId, false, first));
        a0.send(MAGIC_DM_REQUEST, localRequest(amy_.userId, m1.deviceId, false, first));

        for (ProtocolClient* m : { &m0, &m1 }) {
            Frame f;
            QVERIFY2(awaitWhere(*m, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice_.userId; }, &f),
                     "a device of amy got no request");
            QCOMPARE(f.payload.value("toDeviceId").toString(), m->deviceId);
            QVERIFY(!f.payload.value("device").toBool(true));
            const QJsonObject carried = f.payload.value("first").toObject();
            QCOMPARE(carried.value("sendId").toString(), firstId);
            QCOMPARE(carried.value("body").toObject().value("ciphertext").toString(), QStringLiteral("ZnJpZW5k"));
            QCOMPARE(carried.value("key").toObject().value("deviceId").toString(), m->deviceId);

            // Only this device's key: the other devices' are not handed around.
            QVERIFY(!carried.contains("keys"));
        }

        // Nothing for alice's other device: a friend request is no message to copy.
        a1.collect(800);
        QVERIFY(!a1.sawAny(MAGIC_DM_MESSAGE_SENT_COPY));

        // Amy accepts on one device; alice hears it, and the answer travels as an ordinary message.
        m0.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", alice_.userId}, {"toDeviceId", a0.deviceId} });
        Frame accepted;
        QVERIFY2(awaitWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == amy_.userId; },
                            &accepted), "alice was not told amy accepted");

        m0.forget();
        m0.send(MAGIC_DM_MESSAGE_SEND, localMessage(amy_, m0.deviceId, alice_, QStringLiteral("YWNjZXB0")));
        for (ProtocolClient* a : { &a0, &a1 }) {
            Frame got;
            QVERIFY2(awaitWhere(*a, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) {
                         return o.value("body").toObject().value("ciphertext").toString() == QStringLiteral("YWNjZXB0");
                     }, &got), "the answer did not reach a device of alice");
            QCOMPARE(got.payload.value("fromUserId").toString(), amy_.userId);
        }
    }

    void aFirstMessageThatDoesNotReadDropsTheRequest() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, m0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(m0, amy_, 0, &why), qPrintable(why));
        a0.collect(400);
        m0.collect(400);

        const auto nothingReaches = [&](const QJsonObject& request) {
            m0.forget();
            a0.send(MAGIC_DM_REQUEST, request);
            m0.collect(700);
            return !m0.sawAny(MAGIC_DM_REQUEST);
        };
        QString id;
        const QJsonObject good = DmSide::firstMessage(alice_, a0.deviceId, amy_, QStringLiteral("Z29vZA=="), &id);

        // Not an object; no key for the device it goes to; keys that do not read; no send id.
        QJsonObject notObject = localRequest(amy_.userId, m0.deviceId, false);
        notObject.insert("first", QStringLiteral("junk"));
        QVERIFY(nothingReaches(notObject));

        QJsonObject noKey = good;
        QJsonArray othersOnly;
        for (const QJsonValue& k : good.value("keys").toArray())
            if (k.toObject().value("deviceId").toString() != m0.deviceId) othersOnly.append(k);
        othersOnly.append(DmSide::keyEntry(DmSide::randomHex(16), false));
        noKey.insert("keys", othersOnly);
        QVERIFY(nothingReaches(localRequest(amy_.userId, m0.deviceId, false, noKey)));

        QJsonObject badKeys = good;
        badKeys.insert("keys", QJsonArray{ QJsonObject{ {"deviceId", m0.deviceId}, {"ratchetKey", QStringLiteral("x")} } });
        QVERIFY(nothingReaches(localRequest(amy_.userId, m0.deviceId, false, badKeys)));

        QJsonObject noSendId = good;
        noSendId.remove("sendId");
        QVERIFY(nothingReaches(localRequest(amy_.userId, m0.deviceId, false, noSendId)));

        // Too large for a friend request (the cap is 16 KiB here, far below a linked server's first message).
        QJsonObject large = good;
        large.insert("body", QJsonObject{ {"ciphertext", DmSide::randomB64(20 * 1024)}, {"nonce", DmSide::randomB64(24)} });
        QVERIFY(nothingReaches(localRequest(amy_.userId, m0.deviceId, false, large)));

        // A device session never carries one, nor a request to one's own devices.
        QVERIFY(establishDmPair(a0, m0));
        QVERIFY(nothingReaches(localRequest(amy_.userId, m0.deviceId, true, good)));

        // The same request without the bad first message still goes.
        m0.forget();
        a0.send(MAGIC_DM_REQUEST, localRequest(amy_.userId, m0.deviceId, false, good));
        Frame f;
        QVERIFY2(awaitWhere(m0, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice_.userId; }, &f),
                 "a good first message was dropped");
        QCOMPARE(f.payload.value("first").toObject().value("sendId").toString(), id);
    }

    void aFriendRequestWaitsInTheMailboxForADeviceAway() {
        REQUIRE_ALL();
        QString why;

        // Amy's device 2 is away; the request with its first message is held for it and goes when it is back.
        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        a0.collect(300);
        QString away;
        {
            ProtocolClient m2;
            QVERIFY2(sideA_->connect(m2, amy_, 2, &why), qPrintable(why));
            away = m2.deviceId;
            m2.collect(300);
        }
        QVERIFY(!away.isEmpty());

        QString id;
        const QJsonObject first = DmSide::firstMessage(alice_, a0.deviceId, amy_, QStringLiteral("aGVsZA=="), &id);
        a0.send(MAGIC_DM_REQUEST, localRequest(amy_.userId, away, false, first));
        a0.collect(600);

        ProtocolClient back;
        QVERIFY2(sideA_->connect(back, amy_, 2, &why), qPrintable(why));
        Frame f;
        QVERIFY2(awaitWhere(back, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice_.userId; }, &f),
                 "the held request did not come");
        QCOMPARE(f.payload.value("first").toObject().value("sendId").toString(), id);
        QCOMPARE(f.payload.value("first").toObject().value("key").toObject().value("deviceId").toString(), away);
    }

    void aFriendRequestAcrossTheLinkRidesAsTheFirstMessage() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob_, 0, &why), qPrintable(why));
        a0.collect(400);
        b0.collect(400);

        // Bob's server hands his device the sealed friend request with the request, nothing more about it.
        QString firstId;
        const QJsonObject first = DmSide::firstMessage(alice_, a0.deviceId, bob_, QStringLiteral("ZnJpZW5kLXJlbW90ZQ=="), &firstId);
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, bob_.userId, b0.deviceId, false, first));
        Frame f;
        QVERIFY2(awaitWhere(b0, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice_.userId; }, &f),
                 "bob got no request");
        QCOMPARE(f.payload.value("fromServer").toString(), hexA_);
        QCOMPARE(f.payload.value("first").toObject().value("sendId").toString(), firstId);
        QCOMPARE(f.payload.value("first").toObject().value("key").toObject().value("deviceId").toString(), b0.deviceId);

        // Accepted; the answer (a sealed message like any other) reaches alice.
        b0.send(MAGIC_DM_REQUEST_ACCEPT, { {"toServer", hexA_}, {"toUserId", alice_.userId}, {"toDeviceId", a0.deviceId} });
        Frame accepted;
        QVERIFY2(awaitWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob_.userId; },
                            &accepted), "alice was not told bob accepted");

        QString answerId;
        b0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(bob_, b0.deviceId, hexA_, alice_, QStringLiteral("YW5zd2Vy"), &answerId));
        Frame got;
        QVERIFY2(awaitWhere(a0, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == answerId; }, &got),
                 "the answer did not cross the link");
        QCOMPARE(got.payload.value("fromServer").toString(), hexB_);
        QCOMPARE(got.payload.value("body").toObject().value("ciphertext").toString(), QStringLiteral("YW5zd2Vy"));
    }

    // 17h review H1: a friend request canceled (its DM request ended with an END) is gone at the asked person's devices,
    // and their accept later finds no request: nothing is established for the requester.
    void aCanceledFriendRequestIsNotAcceptedLater() {
        REQUIRE_ALL();
        QString why;

        Account cara, dex;
        QVERIFY(sideA_->registerAccount(QStringLiteral("cara"), &cara));
        QVERIFY(sideA_->registerAccount(QStringLiteral("dex"), &dex));
        ProtocolClient c0, d0, d1;
        QVERIFY2(sideA_->connect(c0, cara, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(d0, dex, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(d1, dex, 1, &why), qPrintable(why));
        for (auto* c : { &c0, &d0, &d1 }) c->collect(500);

        // The friend request rides as the first message, one request per device of dex's.
        QString id;
        const QJsonObject first = DmSide::firstMessage(cara, c0.deviceId, dex, QStringLiteral("Y2FuY2Vs"), &id);
        c0.send(MAGIC_DM_REQUEST, localRequest(dex.userId, d0.deviceId, false, first));
        c0.send(MAGIC_DM_REQUEST, localRequest(dex.userId, d1.deviceId, false, first));
        for (ProtocolClient* d : { &d0, &d1 })
            QVERIFY2(awaitWhere(*d, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == cara.userId; },
                                nullptr), "a device of dex got no request");

        // Canceled: both of dex's devices hear the END (their clients drop the request without a word).
        c0.send(MAGIC_DM_SESSION_END, { {"toUserId", dex.userId} });
        for (ProtocolClient* d : { &d0, &d1 })
            QVERIFY2(awaitWhere(*d, MAGIC_DM_SESSION_END, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == cara.userId; },
                                nullptr, 15000), "the cancel never reached a device of dex");

        // A late accept (a device that missed it) finds nothing: told NO_REQUEST, and cara hears no accept.
        d1.forget();
        c0.forget();
        d1.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", cara.userId}, {"toDeviceId", c0.deviceId} });
        Frame refused;
        QVERIFY2(awaitWhere(d1, MAGIC_ERROR, [&](const QJsonObject& o) { return o.value("toUserId").toString() == cara.userId; }, &refused),
                 "an accept with no request left was not answered");
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("NO_REQUEST"));
        QCOMPARE(countWhere(c0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == dex.userId; },
                            1500), 0);

        // Nor does a message on the pair go: there is no conversation.
        d0.forget();
        d1.send(MAGIC_DM_MESSAGE_SEND, localMessage(dex, d1.deviceId, cara, QStringLiteral("bGF0ZQ==")));
        QCOMPARE(countWhere(c0, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == dex.userId; },
                            1500), 0);
    }

private:
    /** @brief Alice's request to amy without a first message, and amy's acceptance, so device sessions may follow. */
    bool establishDmPair(ProtocolClient& a, ProtocolClient& m) {
        a.send(MAGIC_DM_REQUEST, localRequest(amy_.userId, m.deviceId, false));
        Frame f;
        if (!awaitWhere(m, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice_.userId; }, &f))
            return false;
        m.send(MAGIC_DM_REQUEST_ACCEPT, { {"toUserId", alice_.userId}, {"toDeviceId", a.deviceId} });
        return awaitWhere(a, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == amy_.userId; }, &f);
    }
};

QTEST_MAIN(TestProtocolFriends)
#include "tst_protocol_friends.moc"
