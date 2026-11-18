/**
 * @file tst_protocol_plexus.cpp
 * @brief Plexus links between real servers (17g-1).
 *
 * One part of the protocol tests, against three servers of its own: A (the
 * part's server), B and C, every one with PLEXUS_TEST_HOOKS=1, which gives a
 * test/echo item kind and two requests to queue items and read what arrived
 * and what expired. A and B are linked, B and C are linked, A and C are not.
 * A also links with a peer the test plays itself (support/PlexusFixture.h),
 * to look at the answering side of a link exactly.
 *
 * What is checked: the admin frames are an Administrator's or the owner's
 * alone; a link comes up only once both sides added each other; nothing is
 * passed along; a dialer that is not pinned, or that holds no secret for the
 * key it claims, gets a closed connection and nothing else; a key other than
 * the pin cuts the link until it is approved; pause and resume; queued items
 * survive the other server going down and arrive in order, exactly once,
 * when it is back; expiry with a short time to live; unknown kinds are
 * acknowledged and dropped; a link over its inbound limits pauses by itself;
 * blocking a server cuts and refuses it; removing a link clears its queue;
 * and LINKS_CHANGED reaches those who see the page, and nobody else.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"

using synapsys::test::ExtraServer;
using synapsys::test::FakeLinkPeer;

namespace {
    /** @brief The test hooks' requests, which only a server with PLEXUS_TEST_HOOKS=1 knows (server PlexusHandler.h). */
    constexpr quint32 kTestEnqueue = 0x001C00F0;
    constexpr quint32 kTestEnqueueResponse = 0x101C00F0;
    constexpr quint32 kTestObserved = 0x001C00F1;
    constexpr quint32 kTestObservedResponse = 0x101C00F1;

    const QString kEcho = QStringLiteral("test/echo");
}

/**
 * @class TestProtocolPlexus
 * @brief Three linked servers and a played peer.
 */
class TestProtocolPlexus : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexus() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        // Low enough for the played peer to go over in a burst; the real links send far less to A.
        envOverrides_.insert(QStringLiteral("PLEXUS_LINK_RATE"), QStringLiteral("10"));
        // The cases poll the Plexus page; the query budget is not what they check.
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        // Every server its own identity: the .env the credentials come from names one for all of them.
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
    }

private:
    ExtraServer b_, c_;
    bool extrasUp_ = false;
    QString extrasWhy_;

    /** @brief Each server's owner, logged in; made anew when its server restarts (a client connects once). */
    std::unique_ptr<ProtocolClient> adminA_, adminB_, adminC_;
    QString fpA_, fpB_, fpC_;

#define REQUIRE_ALL()                                                                   \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (!extrasUp_) QFAIL(qPrintable(extrasWhy_));                                  \
    } while (false)

    /** @brief A new identity seed, as SERVER_IDENTITY_SEED_B64 takes one. */
    static QString freshSeed() {
        if (sodium_init() < 0) return QString();
        QByteArray seed(32, '\0');
        randombytes_buf(seed.data(), seed.size());
        return QString::fromLatin1(seed.toBase64());
    }

    QString addressOf(quint16 port) const { return QStringLiteral("127.0.0.1:%1").arg(port); }

    /** @brief Asks and waits for the answer, everything buffered before it dropped. */
    static Frame ask(ProtocolClient& c, quint32 magic, quint32 answer, const QJsonObject& body) {
        // A connection that is gone (its server restarting) is not asked: nothing could answer.
        Frame f;
        f.status = 255;
        if (!c.connected()) return f;

        c.forget();
        c.send(magic, body);
        if (!c.await(answer, &f, 10000)) f.status = 255;
        return f;
    }

    static QJsonObject page(ProtocolClient& c) {
        return ask(c, MAGIC_PLEXUS_LINKS_FETCH, MAGIC_PLEXUS_LINKS_FETCH_RESPONSE, {}).payload;
    }

    static QJsonObject linkNamed(const QJsonObject& p, const QString& alias) {
        for (const QJsonValue& v : p.value("links").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    /** @brief Waits until the link named @p alias satisfies @p wanted; the last view of it in @p last. */
    static bool waitLink(ProtocolClient& c, const QString& alias, const std::function<bool(const QJsonObject&)>& wanted,
                         int timeoutMs, QJsonObject* last = nullptr) {
        QElapsedTimer clock;
        clock.start();
        QJsonObject link;
        do {
            link = linkNamed(page(c), alias);
            if (wanted(link)) {
                if (last) *last = link;
                return true;
            }
            QThread::msleep(300);
        } while (clock.elapsed() < timeoutMs);
        if (last) *last = link;
        qWarning().noquote() << "link" << alias << "last seen as" << QJsonDocument(link).toJson(QJsonDocument::Compact);
        return false;
    }

    static bool waitState(ProtocolClient& c, const QString& alias, const QString& state, int timeoutMs = 60000, QJsonObject* last = nullptr) {
        return waitLink(c, alias, [&](const QJsonObject& l) { return l.value("state").toString() == state; }, timeoutMs, last);
    }

    /** @brief Whether @p f says success; its payload for the failure message. */
#define QVERIFY_OK(expr)                                                                \
    do {                                                                                \
        const Frame answered_ = (expr);                                                 \
        QVERIFY2(answered_.status == 0, qPrintable(describe(answered_.payload)));       \
    } while (false)

    static QString describe(const QJsonObject& link) {
        return QString::fromUtf8(QJsonDocument(link).toJson(QJsonDocument::Compact));
    }

    static Frame add(ProtocolClient& c, const QString& alias, const QString& address, const QString& fingerprint) {
        return ask(c, MAGIC_PLEXUS_LINK_ADD, MAGIC_PLEXUS_LINK_ADD_RESPONSE,
                   { {"alias", alias}, {"address", address}, {"fingerprint", fingerprint} });
    }

    static Frame pause(ProtocolClient& c, const QString& alias, bool paused) {
        return ask(c, MAGIC_PLEXUS_LINK_PAUSE, MAGIC_PLEXUS_LINK_PAUSE_RESPONSE, { {"alias", alias}, {"paused", paused} });
    }

    static Frame enqueue(ProtocolClient& c, const QString& alias, const QByteArray& body, const QString& kind = kEcho, int ttlSeconds = 0) {
        QJsonObject request{ {"alias", alias}, {"kind", kind}, {"body", QString::fromLatin1(body.toBase64())} };
        if (ttlSeconds > 0) request.insert("ttlSeconds", ttlSeconds);
        return ask(c, kTestEnqueue, kTestEnqueueResponse, request);
    }

    static QJsonObject observed(ProtocolClient& c) { return ask(c, kTestObserved, kTestObservedResponse, {}).payload; }

    /** @brief The bodies test/echo took from the server with fingerprint @p from, in the order taken. */
    static QStringList bodiesFrom(ProtocolClient& c, const QString& from) {
        QStringList out;
        for (const QJsonValue& v : observed(c).value("received").toArray()) {
            const QJsonObject o = v.toObject();
            if (o.value("from").toString() == from)
                out << QString::fromUtf8(QByteArray::fromBase64(o.value("body").toString().toLatin1()));
        }
        return out;
    }

    /** @brief Waits until @p c's server took @p count items from @p from. */
    static QStringList awaitBodies(ProtocolClient& c, const QString& from, int count, int timeoutMs = 20000) {
        QElapsedTimer clock;
        clock.start();
        QStringList got;
        do {
            got = bodiesFrom(c, from);
            if (got.size() >= count) return got;
            QThread::msleep(250);
        } while (clock.elapsed() < timeoutMs);
        return got;
    }

    /** @brief A's queue rows as stored, for a failing case to report. */
    QString queueRows() {
        QStringList out;
        for (const QVariantList& r : server_.query(QStringLiteral("SELECT q.seq, l.alias, q.body FROM plexus_queue q JOIN plexus_links l "
                                                                  "ON l.link_id = q.link_id ORDER BY q.seq")))
            out << QStringLiteral("%1/%2/%3").arg(r.value(0).toString(), r.value(1).toString(), QString::fromUtf8(r.value(2).toByteArray()));
        return out.join(QLatin1Char(' '));
    }

    bool relogin(ExtraServer& server, std::unique_ptr<ProtocolClient>& c) {
        c = std::make_unique<ProtocolClient>();
        QString why;
        if (!server.loginOwner(*c, &why)) {
            qWarning().noquote() << "owner login failed:" << why;
            return false;
        }
        c->collect(300);
        return true;
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        // B and C, set alike, on databases of their own.
        QHash<QString, QString> env{
            {"PLEXUS_TEST_HOOKS", "1"},
            {"SEND_STALL_SECS", "3"},
            {"MAX_CONNECTIONS_PER_ADDRESS", "40"},
            {"MAX_SESSIONS_PER_ACCOUNT", "12"},
            {"MAX_PRELOGIN_PER_ADDRESS", "30"},
            {"ACCEPT_RATE_LIMIT", "100000"},
            {"LOGIN_RATE_LIMIT", "100000"},
            {"PASSWORD_OP_RATE_LIMIT", "100000"},
            {"QUERY_RATE_LIMIT", "100000"},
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
        if (!loginOwner(*adminA_, &f) || f.status != 0 || !relogin(b_, adminB_) || !relogin(c_, adminC_)) {
            extrasWhy_ = QStringLiteral("an owner could not log in");
            return;
        }
        adminA_->collect(300);

        fpA_ = page(*adminA_).value("ownFingerprint").toString();
        fpB_ = page(*adminB_).value("ownFingerprint").toString();
        fpC_ = page(*adminC_).value("ownFingerprint").toString();
        extrasUp_ = !fpA_.isEmpty() && !fpB_.isEmpty() && !fpC_.isEmpty();
        if (!extrasUp_) extrasWhy_ = QStringLiteral("no own fingerprint on the Plexus page");
    }

    void cleanupTestCase() {
        adminA_.reset();
        adminB_.reset();
        adminC_.reset();
        b_.fixture().stop();
        c_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void adminFramesAreTheAdministratorsAlone() {
        REQUIRE_ALL();

        ProtocolClient bob;
        Frame f;
        QVERIFY(login(bob, userB_, passB_, &f) && f.status == 0);

        f = ask(bob, MAGIC_PLEXUS_LINKS_FETCH, MAGIC_PLEXUS_LINKS_FETCH_RESPONSE, {});
        QCOMPARE(f.status, quint8(1));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PERMISSION"));

        f = add(bob, QStringLiteral("kestrel"), addressOf(b_.port()), fpB_);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PERMISSION"));
        QCOMPARE(f.payload.value("alias").toString(), QStringLiteral("kestrel"));

        f = ask(bob, MAGIC_PLEXUS_SERVER_BLOCK, MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE, { {"fingerprint", fpB_}, {"blocked", true} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PERMISSION"));

        // The test hooks too.
        f = ask(bob, kTestObserved, kTestObservedResponse, {});
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PERMISSION"));

        // The owner sees the page: its own fingerprint, the cap, nothing linked yet.
        const QJsonObject p = page(*adminA_);
        QCOMPARE(p.value("status").toString(), QStringLiteral("success"));
        QCOMPARE(p.value("ownFingerprint").toString(), synapsys::network::identityFingerprint(adminA_->serverIdentityKey()));
        QCOMPARE(p.value("max").toInt(), 64);
        QVERIFY(p.value("links").toArray().isEmpty());
        QVERIFY(p.value("blockedServers").toArray().isEmpty());
    }

    void addRefusesWhatIsNotALink() {
        REQUIRE_ALL();

        const auto error = [&](const QString& alias, const QString& address, const QString& fp) {
            return add(*adminA_, alias, address, fp).payload.value("error").toString();
        };
        QCOMPARE(error(QStringLiteral("9lives"), addressOf(b_.port()), fpB_), QStringLiteral("ALIAS_INVALID"));
        QCOMPARE(error(QStringLiteral("has space"), addressOf(b_.port()), fpB_), QStringLiteral("ALIAS_INVALID"));
        QCOMPARE(error(QStringLiteral("kestrel"), QStringLiteral("https://x.example/"), fpB_), QStringLiteral("ADDRESS_INVALID"));
        QCOMPARE(error(QStringLiteral("kestrel"), addressOf(b_.port()), fpB_.left(30)), QStringLiteral("FINGERPRINT_INVALID"));
        QCOMPARE(error(QStringLiteral("kestrel"), addressOf(b_.port()), fpA_), QStringLiteral("OWN_SERVER"));

        const Frame missing = ask(*adminA_, MAGIC_PLEXUS_LINK_ADD, MAGIC_PLEXUS_LINK_ADD_RESPONSE, { {"alias", "kestrel"} });
        QCOMPARE(missing.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        QVERIFY(page(*adminA_).value("links").toArray().isEmpty());
    }

    void linkComesUpOnlyWhenBothAdded() {
        REQUIRE_ALL();

        // A second owner session and a member, to see who is told.
        ProtocolClient watcher, bob;
        Frame f;
        QVERIFY(loginOwner(watcher, &f) && f.status == 0);
        QVERIFY(login(bob, userB_, passB_, &f) && f.status == 0);
        watcher.collect(300);
        watcher.forget();
        bob.collect(300);
        bob.forget();

        // A adds B, with the fingerprint typed in capitals and spaces: as B's operator read it out.
        f = add(*adminA_, QStringLiteral("Kestrel"), addressOf(b_.port()), fpB_.toUpper().replace(QLatin1Char(':'), QLatin1Char(' ')));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("alias").toString(), QStringLiteral("kestrel"));

        QVERIFY2(watcher.await(MAGIC_PLEXUS_LINKS_CHANGED, nullptr, 8000), "an owner session was not told the page changed");
        bob.collect(1500);
        QVERIFY2(!bob.sawAny(MAGIC_PLEXUS_LINKS_CHANGED), "a member was told the Plexus page changed");

        // Only one side: B turns A away, and A says it waits for B.
        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("waiting"), 15000, &last), qPrintable(describe(last)));
        QCOMPARE(last.value("fingerprint").toString(), fpB_);
        QCOMPARE(last.value("address").toString(), addressOf(b_.port()));
        QVERIFY(page(*adminB_).value("links").toArray().isEmpty());

        // The same server or the same alias again.
        QCOMPARE(add(*adminA_, QStringLiteral("other"), addressOf(b_.port()), fpB_).payload.value("error").toString(),
                 QStringLiteral("ALREADY_LINKED"));
        QCOMPARE(add(*adminA_, QStringLiteral("kestrel"), addressOf(c_.port()), fpC_).payload.value("error").toString(),
                 QStringLiteral("ALIAS_TAKEN"));

        // B adds A: up on both sides, link/v1 and dm/v1 (protocol 60) agreed.
        QVERIFY_OK(add(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA_));
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
        QVERIFY2(waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
        const QJsonArray agreed = last.value("features").toArray();
        QVERIFY2(agreed.contains(QStringLiteral("link/v1")) && agreed.contains(QStringLiteral("dm/v1")),
                 qPrintable(QJsonDocument(agreed).toJson(QJsonDocument::Compact)));
        QCOMPARE(last.value("linkVersion").toInt(), 1);
        QVERIFY(last.value("lastError").toString().isEmpty());

        // The add is in A's audit log, under the owner.
        Frame log;
        adminA_->forget();
        QVERIFY(auditPage(*adminA_, { {"action", "plexus.link_add"} }, &log));
        const QJsonArray entries = log.payload.value("entries").toArray();
        QVERIFY(!entries.isEmpty());
        QCOMPARE(entries.first().toObject().value("actor").toObject().value("id").toString(), ownerId_);
    }

    void itemsArriveInOrderExactlyOnce() {
        REQUIRE_ALL();

        for (int i = 1; i <= 3; ++i) {
            const Frame f = enqueue(*adminA_, QStringLiteral("kestrel"), QStringLiteral("first-%1").arg(i).toUtf8());
            QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
            QVERIFY(f.payload.value("seq").toDouble() >= 1);
        }

        const QStringList got = awaitBodies(*adminB_, fpA_, 3);
        QCOMPARE(got, QStringList({ "first-1", "first-2", "first-3" }));
        QVERIFY2(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 10000),
                 "A still holds items B took");

        // Nothing comes twice.
        QThread::msleep(1500);
        QCOMPARE(bodiesFrom(*adminB_, fpA_).size(), 3);

        // Not a link this server knows: nothing to queue.
        QCOMPARE(enqueue(*adminA_, QStringLiteral("nowhere"), "x").payload.value("error").toString(), QStringLiteral("NO_SUCH_LINK"));
    }

    void twoWayTrafficAtTheLimitDoesNotPause() {
        REQUIRE_ALL();

        // A takes 10 items a second, B 50: each paces to 80 % of the lower, as the hellos announced.
        const int fromA = bodiesFrom(*adminB_, fpA_).size();
        const int fromB = bodiesFrom(*adminA_, fpB_).size();
        for (int i = 1; i <= 40; ++i) {
            QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), QStringLiteral("a-to-b-%1").arg(i).toUtf8()));
            QVERIFY_OK(enqueue(*adminB_, QStringLiteral("syntagma"), QStringLiteral("b-to-a-%1").arg(i).toUtf8()));
        }

        QCOMPARE(awaitBodies(*adminB_, fpA_, fromA + 40, 30000).size(), fromA + 40);
        QCOMPARE(awaitBodies(*adminA_, fpB_, fromB + 40, 30000).size(), fromB + 40);
        QCOMPARE(bodiesFrom(*adminA_, fpB_).last(), QStringLiteral("b-to-a-40"));

        // Nobody struck: both still up, neither paused.
        for (const auto& [admin, alias] : { std::make_pair(adminA_.get(), QStringLiteral("kestrel")),
                                            std::make_pair(adminB_.get(), QStringLiteral("syntagma")) }) {
            const QJsonObject link = linkNamed(page(*admin), alias);
            QVERIFY2(link.value("state").toString() == QLatin1String("up") && !link.value("autoPaused").toBool(), qPrintable(describe(link)));
        }
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 10000));
        QVERIFY(waitLink(*adminB_, QStringLiteral("syntagma"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 10000));
    }

    void aLostAcknowledgementDoesNotLoop() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer lossy;
        QVERIFY_OK(add(*adminA_, QStringLiteral("lossy"), QStringLiteral("127.0.0.1:9"), lossy.fingerprint()));

        // A receives 20, acknowledges them; the peer drops the connection as if the acknowledgement were lost.
        QVERIFY2(lossy.open(server_.port(), &why) && lossy.hello(&why), qPrintable(why));
        for (quint64 seq = 1; seq <= 20; ++seq) lossy.sendItem(seq, kEcho, QStringLiteral("in-%1").arg(seq).toUtf8(), seq == 1);
        Frame f;
        quint64 acked = 0;
        while (acked < 20 && lossy.await(MAGIC_PLEXUS_LINK_ACK, &f, 8000)) acked = static_cast<quint64>(f.payload.value("upTo").toDouble());
        QCOMPARE(acked, quint64(20));
        lossy.close();

        // Resent from its oldest, A acknowledges only what it was resent, never ahead of it.
        QVERIFY2(lossy.open(server_.port(), &why) && lossy.hello(&why), qPrintable(why));
        for (quint64 seq = 1; seq <= 5; ++seq) lossy.sendItem(seq, kEcho, QStringLiteral("in-%1").arg(seq).toUtf8(), seq == 1);
        quint64 highest = 0;
        for (const Frame& frame : lossy.collect(1500))
            if (frame.magic == MAGIC_PLEXUS_LINK_ACK) highest = std::max<quint64>(highest, static_cast<quint64>(frame.payload.value("upTo").toDouble()));
        QCOMPARE(highest, quint64(5));
        for (quint64 seq = 6; seq <= 21; ++seq) lossy.sendItem(seq, kEcho, QStringLiteral("in-%1").arg(seq).toUtf8());
        acked = 0;
        while (acked < 21 && lossy.await(MAGIC_PLEXUS_LINK_ACK, &f, 8000)) acked = static_cast<quint64>(f.payload.value("upTo").toDouble());
        QCOMPARE(acked, quint64(21));
        const QStringList taken = bodiesFrom(*adminA_, lossy.fingerprint());
        QCOMPARE(taken.size(), 21);
        QCOMPARE(taken.last(), QStringLiteral("in-21"));

        // A sends 20, more than one batch; the peer takes them and drops the connection before acknowledging.
        for (int i = 1; i <= 20; ++i) QVERIFY_OK(enqueue(*adminA_, QStringLiteral("lossy"), QStringLiteral("out-%1").arg(i).toUtf8()));
        int got = 0;
        while (got < 20 && lossy.await(MAGIC_PLEXUS_LINK_FRAME, &f, 8000)) ++got;
        QCOMPARE(got, 20);
        lossy.close();

        // After the reconnect everything comes again from the oldest; acknowledged, even past it, the queue drains.
        QVERIFY2(lossy.open(server_.port(), &why) && lossy.hello(&why), qPrintable(why));
        quint64 last = 0;
        bool firstJumps = false;
        for (int i = 0; i < 20 && lossy.await(MAGIC_PLEXUS_LINK_FRAME, &f, 8000); ++i) {
            if (i == 0) firstJumps = f.payload.value("seq").toInt() == 1 && f.payload.value("jump").toBool();
            last = static_cast<quint64>(f.payload.value("seq").toDouble());
        }
        QVERIFY2(firstJumps, "the resend did not begin at the oldest, marked as a jump");
        QCOMPARE(last, quint64(20));
        lossy.send(MAGIC_PLEXUS_LINK_ACK, { {"upTo", 25} });
        QVERIFY(waitLink(*adminA_, QStringLiteral("lossy"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 8000));
        QVERIFY(lossy.connected());

        QThread::msleep(1500);
        for (const QJsonValue& v : observed(*adminA_).value("expired").toArray())
            QVERIFY2(v.toObject().value("alias").toString() != QLatin1String("lossy"), "an item that arrived was reported expired");

        lossy.close();
        QVERIFY_OK(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "lossy"} }));
    }

    void upInboundWhileAnAddressAnswersWithAnotherKey() {
        REQUIRE_ALL();
        QString why;

        // A pins the played peer's key at B's address: the dial meets B's key.
        FakeLinkPeer mirage;
        QVERIFY_OK(add(*adminA_, QStringLiteral("mirage"), addressOf(b_.port()), mirage.fingerprint()));
        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("mirage"), QStringLiteral("keyChanged"), 15000, &last), qPrintable(describe(last)));
        QCOMPARE(last.value("pendingFingerprint").toString(), fpB_);

        // The real server reaches A inbound and proves the pinned key: the link carries traffic, the other key still shown.
        QVERIFY2(mirage.open(server_.port(), &why) && mirage.hello(&why), qPrintable(why));
        QVERIFY2(waitState(*adminA_, QStringLiteral("mirage"), QStringLiteral("up"), 8000, &last), qPrintable(describe(last)));
        QCOMPARE(last.value("pendingFingerprint").toString(), fpB_);
        mirage.sendItem(1, kEcho, "through", true);
        Frame f;
        QVERIFY(mirage.await(MAGIC_PLEXUS_LINK_ACK, &f));
        QCOMPARE(bodiesFrom(*adminA_, mirage.fingerprint()), QStringList({ "through" }));

        // Approving the pinned key keeps it and forgets the other; audited as such.
        QVERIFY_OK(ask(*adminA_, MAGIC_PLEXUS_LINK_APPROVE, MAGIC_PLEXUS_LINK_APPROVE_RESPONSE,
                       { {"alias", "mirage"}, {"fingerprint", mirage.fingerprint()} }));
        last = linkNamed(page(*adminA_), QStringLiteral("mirage"));
        QVERIFY2(last.value("pendingFingerprint").toString().isEmpty() && last.value("state").toString() == QLatin1String("up"),
                 qPrintable(describe(last)));
        QCOMPARE(last.value("fingerprint").toString(), mirage.fingerprint());
        QVERIFY(mirage.connected());

        bool audited = false;
        for (int i = 0; i < 20 && !audited; ++i) {
            Frame log;
            adminA_->forget();
            QVERIFY(auditPage(*adminA_, { {"action", "plexus.link_key_kept"} }, &log));
            audited = !log.payload.value("entries").toArray().isEmpty();
            if (!audited) QThread::msleep(250);
        }
        QVERIFY2(audited, "keeping the pinned key is not in the audit log");

        mirage.close();
        QVERIFY_OK(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "mirage"} }));
    }

    void unpinnedDialerGetsAClosedConnection() {
        REQUIRE_ALL();
        QString why;

        // A key A never added: closed, and not a byte of answer.
        {
            FakeLinkPeer stranger;
            QVERIFY2(stranger.open(server_.port(), &why), qPrintable(why));
            stranger.send(MAGIC_PLEXUS_LINK_HELLO, stranger.helloBody());
            QVERIFY2(stranger.awaitDisconnect(), "an unpinned hello was not closed");
            QVERIFY(stranger.collect(100).isEmpty());
        }

        // A's own key: closed.
        {
            FakeLinkPeer mirror;
            QVERIFY2(mirror.open(server_.port(), &why), qPrintable(why));
            mirror.send(MAGIC_PLEXUS_LINK_HELLO, mirror.helloBody(mirror.serverKey()));
            QVERIFY(mirror.awaitDisconnect());
            QVERIFY(mirror.collect(100).isEmpty());
        }

        // B's key, which A has pinned, without B's secret to sign for it: closed before any answer,
        // so it does not even learn that A links with B.
        {
            ProtocolClient probeB;
            QVERIFY2(probeB.open(b_.port(), &why), qPrintable(why));
            const QByteArray keyOfB = probeB.serverIdentityKey();

            FakeLinkPeer impostor;
            QVERIFY2(impostor.open(server_.port(), &why), qPrintable(why));
            impostor.send(MAGIC_PLEXUS_LINK_HELLO, impostor.helloBody(keyOfB));
            QVERIFY2(impostor.awaitDisconnect(), "a hello for a pinned key it cannot sign for was not closed");
            QVERIFY2(impostor.collect(100).isEmpty(), "a hello for a pinned key it cannot sign for was answered");
        }

        // A pinned key of its own, but a hello with no signature, or with one that is not: closed, no answer.
        {
            FakeLinkPeer unsigned_;
            QVERIFY_OK(add(*adminA_, QStringLiteral("unsigned"), QStringLiteral("127.0.0.1:9"), unsigned_.fingerprint()));
            for (const auto how : { FakeLinkPeer::HelloSignature::Missing, FakeLinkPeer::HelloSignature::Garbage }) {
                QVERIFY2(unsigned_.open(server_.port(), &why), qPrintable(why));
                unsigned_.send(MAGIC_PLEXUS_LINK_HELLO, unsigned_.helloBody(QByteArray(), how));
                QVERIFY2(unsigned_.awaitDisconnect(), "an unsigned or badly signed hello was not closed");
                QVERIFY2(unsigned_.collect(100).isEmpty(), "an unsigned or badly signed hello was answered");
            }

            // Signed, the same peer is answered: what closed it was the signature.
            QVERIFY2(unsigned_.open(server_.port(), &why) && unsigned_.hello(&why), qPrintable(why));
            unsigned_.close();
            QVERIFY_OK(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "unsigned"} }));
        }
        QVERIFY(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 15000));

        // A link frame from a client connection, logged in or not: closed.
        {
            ProtocolClient bob;
            Frame f;
            QVERIFY(login(bob, userB_, passB_, &f) && f.status == 0);
            bob.send(MAGIC_PLEXUS_LINK_FRAME, { {"seq", 1}, {"kind", kEcho}, {"body", ""} });
            QVERIFY2(bob.awaitDisconnect(), "a member's link frame was not closed");
        }
        {
            ProtocolClient anyone;
            QVERIFY2(anyone.open(server_.port(), &why), qPrintable(why));
            anyone.send(MAGIC_PLEXUS_LINK_PING, { {"nonce", QString::fromLatin1(QByteArray(16, 'n').toBase64())} });
            QVERIFY(anyone.awaitDisconnect());
        }
    }

    void aPlayedPeerLinksAndCarriesItems() {
        REQUIRE_ALL();
        QString why;

        // A adds the played peer at an address nothing answers: A cannot dial it, but takes its dial.
        FakeLinkPeer probe;
        QVERIFY_OK(add(*adminA_, QStringLiteral("probe"), QStringLiteral("127.0.0.1:9"), probe.fingerprint()));
        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("probe"), QStringLiteral("unreachable"), 15000, &last), qPrintable(describe(last)));
        QVERIFY(!last.value("lastError").toString().isEmpty());

        QVERIFY2(probe.open(server_.port(), &why), qPrintable(why));
        QVERIFY2(probe.hello(&why), qPrintable(why));
        QVERIFY2(waitState(*adminA_, QStringLiteral("probe"), QStringLiteral("up"), 8000, &last), qPrintable(describe(last)));

        // In order, a duplicate acknowledged and dropped.
        probe.sendItem(1, kEcho, "p1", true);
        probe.sendItem(2, kEcho, "p2");
        probe.sendItem(2, kEcho, "p2");
        quint64 acked = 0;
        Frame f;
        while (acked < 2 && probe.await(MAGIC_PLEXUS_LINK_ACK, &f, 8000)) acked = static_cast<quint64>(f.payload.value("upTo").toDouble());
        QCOMPARE(acked, quint64(2));
        QCOMPARE(bodiesFrom(*adminA_, probe.fingerprint()), QStringList({ "p1", "p2" }));

        // Liveness.
        const QString nonce = QString::fromLatin1(QByteArray(16, 'z').toBase64());
        probe.send(MAGIC_PLEXUS_LINK_PING, { {"nonce", nonce} });
        QVERIFY(probe.await(MAGIC_PLEXUS_LINK_PONG, &f));
        QCOMPARE(f.payload.value("nonce").toString(), nonce);

        // A's queue towards it: the first marked a jump, numbered from 1, gone once acknowledged.
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("probe"), "q1"));
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("probe"), "q2"));
        Frame first, second;
        QVERIFY(probe.await(MAGIC_PLEXUS_LINK_FRAME, &first));
        QVERIFY(probe.await(MAGIC_PLEXUS_LINK_FRAME, &second));
        QCOMPARE(first.payload.value("seq").toInt(), 1);
        QVERIFY(first.payload.value("jump").toBool());
        QCOMPARE(QByteArray::fromBase64(first.payload.value("body").toString().toLatin1()), QByteArray("q1"));
        QCOMPARE(second.payload.value("seq").toInt(), 2);
        QVERIFY(!second.payload.value("jump").toBool());
        probe.send(MAGIC_PLEXUS_LINK_ACK, { {"upTo", 2} });
        QVERIFY(waitLink(*adminA_, QStringLiteral("probe"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 8000));

        // A gap closes the link.
        probe.sendItem(4, kEcho, "p4");
        QVERIFY2(probe.awaitDisconnect(), "an item out of order did not close the link");
        QCOMPARE(bodiesFrom(*adminA_, probe.fingerprint()).size(), 2);

        // A client's request on a link closes it.
        QVERIFY2(probe.open(server_.port(), &why) && probe.hello(&why), qPrintable(why));
        probe.send(MAGIC_TYPING_START, { {"channelId", "1"} });
        QVERIFY2(probe.awaitDisconnect(), "a client frame on a link did not close it");

        // An acknowledgement of more than was sent is taken as up to what was sent: nothing to let go of here.
        QVERIFY2(probe.open(server_.port(), &why) && probe.hello(&why), qPrintable(why));
        probe.send(MAGIC_PLEXUS_LINK_ACK, { {"upTo", 50} });
        probe.collect(500);
        QVERIFY2(probe.connected(), "an acknowledgement past what was sent cut the link");
        probe.close();

        // The same epoch goes on from what was taken; a new one numbers from 1 again.
        QVERIFY2(probe.open(server_.port(), &why) && probe.hello(&why), qPrintable(why));
        probe.sendItem(3, kEcho, "p3", true);
        QVERIFY(probe.await(MAGIC_PLEXUS_LINK_ACK, &f));
        probe.setEpoch(QByteArray(16, '\x42'));
        QVERIFY2(probe.open(server_.port(), &why) && probe.hello(&why), qPrintable(why));
        probe.sendItem(1, kEcho, "fresh-1", true);
        QVERIFY(probe.await(MAGIC_PLEXUS_LINK_ACK, &f));
        QCOMPARE(f.payload.value("upTo").toInt(), 1);
        QCOMPARE(bodiesFrom(*adminA_, probe.fingerprint()), QStringList({ "p1", "p2", "p3", "fresh-1" }));
        probe.close();
    }

    void keyChangedCutsUntilApproved() {
        REQUIRE_ALL();

        // B pins a key C does not hold.
        QByteArray wrong(32, '\0');
        randombytes_buf(wrong.data(), wrong.size());
        const QString wrongFp = QString::fromLatin1(wrong.toHex());
        QVERIFY_OK(add(*adminB_, QStringLiteral("basalt"), addressOf(c_.port()), wrongFp));

        QJsonObject last;
        QVERIFY2(waitState(*adminB_, QStringLiteral("basalt"), QStringLiteral("keyChanged"), 15000, &last), qPrintable(describe(last)));
        QCOMPARE(last.value("pendingFingerprint").toString(), fpC_);

        // C adds B rightly, and still gets no link: B carries nothing until it is approved.
        QVERIFY_OK(add(*adminC_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB_));
        QVERIFY2(waitState(*adminC_, QStringLiteral("kestrel"), QStringLiteral("waiting"), 15000, &last), qPrintable(describe(last)));
        QThread::msleep(1500);
        QCOMPARE(linkNamed(page(*adminB_), QStringLiteral("basalt")).value("state").toString(), QStringLiteral("keyChanged"));

        // Approving: only the key it presented, only where a key changed.
        Frame f = ask(*adminB_, MAGIC_PLEXUS_LINK_APPROVE, MAGIC_PLEXUS_LINK_APPROVE_RESPONSE, { {"alias", "basalt"}, {"fingerprint", fpA_} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("FINGERPRINT_MISMATCH"));
        f = ask(*adminB_, MAGIC_PLEXUS_LINK_APPROVE, MAGIC_PLEXUS_LINK_APPROVE_RESPONSE, { {"alias", "syntagma"}, {"fingerprint", fpA_} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_KEY_CHANGED"));
        f = ask(*adminB_, MAGIC_PLEXUS_LINK_APPROVE, MAGIC_PLEXUS_LINK_APPROVE_RESPONSE, { {"alias", "basalt"}, {"fingerprint", fpC_} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));

        QVERIFY2(waitState(*adminB_, QStringLiteral("basalt"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
        QCOMPARE(last.value("fingerprint").toString(), fpC_);
        QVERIFY(last.value("pendingFingerprint").toString().isEmpty());
        QVERIFY2(waitState(*adminC_, QStringLiteral("kestrel"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
    }

    void noTrustIsPassedAlong() {
        REQUIRE_ALL();

        // C adds A, which never added C: B between them changes nothing.
        QVERIFY_OK(add(*adminC_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA_));
        QJsonObject last;
        QVERIFY2(waitState(*adminC_, QStringLiteral("syntagma"), QStringLiteral("waiting"), 15000, &last), qPrintable(describe(last)));
        QThread::msleep(2000);
        QCOMPARE(linkNamed(page(*adminC_), QStringLiteral("syntagma")).value("state").toString(), QStringLiteral("waiting"));

        // A knows B and the played peer, never C; nothing for C can be queued on A, nor reaches C through B.
        const QJsonArray links = page(*adminA_).value("links").toArray();
        for (const QJsonValue& v : links) QVERIFY(v.toObject().value("fingerprint").toString() != fpC_);
        QCOMPARE(enqueue(*adminA_, QStringLiteral("basalt"), "via-b").payload.value("error").toString(), QStringLiteral("NO_SUCH_LINK"));
        QVERIFY(bodiesFrom(*adminC_, fpA_).isEmpty());

        QVERIFY_OK(ask(*adminC_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "syntagma"} }));
    }

    void pauseAndResume() {
        REQUIRE_ALL();

        QCOMPARE(pause(*adminA_, QStringLiteral("kestrel"), true).payload.value("paused").toBool(), true);
        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("paused"), 8000, &last), qPrintable(describe(last)));
        QVERIFY(!last.value("autoPaused").toBool());
        QVERIFY2(waitLink(*adminB_, QStringLiteral("syntagma"), [](const QJsonObject& l) { return l.value("state").toString() != "up"; }, 10000),
                 "B still has the link A paused");

        // Queued while paused, sent once resumed.
        const int before = bodiesFrom(*adminB_, fpA_).size();
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "while-paused"));
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 1; }, 5000));
        QThread::msleep(1000);
        QVERIFY(!bodiesFrom(*adminB_, fpA_).contains("while-paused"));

        QVERIFY_OK(pause(*adminA_, QStringLiteral("kestrel"), false));
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
        const QStringList got = awaitBodies(*adminB_, fpA_, before + 1);
        QCOMPARE(got.size(), before + 1);
        QCOMPARE(got.last(), QStringLiteral("while-paused"));

        // Acknowledged: gone from A's queue too.
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 10000));
    }

    void queuedItemsSurviveARestartExactlyOnce() {
        REQUIRE_ALL();

        // B goes down; A queues. (A client connects once: a new one for after.)
        adminB_ = std::make_unique<ProtocolClient>();
        b_.fixture().stopKeepingDatabases();
        QJsonObject last;
        QVERIFY2(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("state").toString() != "up"; }, 15000, &last),
                 qPrintable(describe(last)));

        for (int i = 1; i <= 5; ++i)
            QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), QStringLiteral("drain-%1").arg(i).toUtf8()));
        QVERIFY2(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 5; }, 5000, &last),
                 qPrintable(describe(last) + QStringLiteral(" rows: ") + queueRows()));
        QVERIFY(last.value("oldestQueuedMs").toDouble() > 0);

        // B back, on the same databases: what it receives now is the five, in order, once each.
        QString why;
        QVERIFY2(b_.fixture().restart(&why), qPrintable(why));
        QVERIFY(relogin(b_, adminB_));
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 30000, &last), qPrintable(describe(last)));

        QStringList got = awaitBodies(*adminB_, fpA_, 5, 20000);
        QCOMPARE(got, QStringList({ "drain-1", "drain-2", "drain-3", "drain-4", "drain-5" }));
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 10000));

        // And on from there: nothing comes again.
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "after-1"));
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "after-2"));
        got = awaitBodies(*adminB_, fpA_, 7, 15000);
        QThread::msleep(1000);
        got = bodiesFrom(*adminB_, fpA_);
        QCOMPARE(got, QStringList({ "drain-1", "drain-2", "drain-3", "drain-4", "drain-5", "after-1", "after-2" }));
    }

    void expiryWithAShortTtl() {
        REQUIRE_ALL();

        QVERIFY_OK(pause(*adminA_, QStringLiteral("kestrel"), true));
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "short-lived", kEcho, 1));

        // Dropped by the sweep, told to the hook, gone from the queue.
        QElapsedTimer clock;
        clock.start();
        bool seen = false;
        while (!seen && clock.elapsed() < 10000) {
            for (const QJsonValue& v : observed(*adminA_).value("expired").toArray()) {
                const QJsonObject o = v.toObject();
                if (o.value("alias").toString() == QLatin1String("kestrel")
                    && QByteArray::fromBase64(o.value("body").toString().toLatin1()) == "short-lived")
                    seen = true;
            }
            if (!seen) QThread::msleep(250);
        }
        QVERIFY2(seen, "the expired item was not reported");
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 5000));

        QVERIFY_OK(pause(*adminA_, QStringLiteral("kestrel"), false));
        QVERIFY(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 20000));
        QThread::msleep(1500);
        QVERIFY(!bodiesFrom(*adminB_, fpA_).contains("short-lived"));
    }

    void unknownKindsAreAcknowledgedAndDropped() {
        REQUIRE_ALL();

        const int before = bodiesFrom(*adminB_, fpA_).size();
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "nobody-knows", QStringLiteral("test/unknown")));
        QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "behind-it"));

        // The unknown one does not hold up the one behind it, and leaves A's queue.
        const QStringList got = awaitBodies(*adminB_, fpA_, before + 1);
        QVERIFY2(!got.isEmpty(), "nothing arrived");
        QCOMPARE(got.last(), QStringLiteral("behind-it"));
        QVERIFY(!got.contains("nobody-knows"));
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 0; }, 8000));
    }

    void overTheLimitsALinkPausesItself() {
        REQUIRE_ALL();
        QString why;

        // The played peer sends far past PLEXUS_LINK_RATE=10 (a burst of 40), five times over.
        ProtocolClient watcher;
        Frame f;
        QVERIFY(loginOwner(watcher, &f) && f.status == 0);
        watcher.collect(300);

        FakeLinkPeer probe;
        probe.setEpoch(QByteArray(16, '\x42'));
        // A peer of its own, added fresh under its own alias.
        QVERIFY_OK(add(*adminA_, QStringLiteral("flood"), QStringLiteral("127.0.0.1:9"), probe.fingerprint()));
        for (int round = 0; round < 5; ++round) {
            QVERIFY2(probe.open(server_.port(), &why), qPrintable(why));
            QVERIFY2(probe.hello(&why), qPrintable(QStringLiteral("round %1: %2").arg(round).arg(why)));
            // Items count against the item budget; acknowledgements and liveness have a larger one of their own.
            for (int i = 0; i < 80 && probe.connected(); ++i) probe.sendItem(1, kEcho, "flood", true);
            QVERIFY2(probe.awaitDisconnect(), qPrintable(QStringLiteral("round %1 was not cut").arg(round)));
        }

        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("flood"), QStringLiteral("paused"), 8000, &last), qPrintable(describe(last)));
        QVERIFY(last.value("autoPaused").toBool());
        QVERIFY(watcher.await(MAGIC_PLEXUS_LINKS_CHANGED, nullptr, 5000));

        // Paused: its hello is turned away until resumed by hand.
        QVERIFY2(probe.open(server_.port(), &why), qPrintable(why));
        QVERIFY(!probe.hello(&why));

        // In the audit log, under the console: written just after the pause itself.
        bool audited = false;
        for (int i = 0; i < 20 && !audited; ++i) {
            Frame log;
            adminA_->forget();
            QVERIFY(auditPage(*adminA_, { {"action", "plexus.link_auto_pause"} }, &log));
            const QJsonArray entries = log.payload.value("entries").toArray();
            audited = !entries.isEmpty() && entries.first().toObject().value("actor").toObject().value("console").toBool();
            if (!audited) QThread::msleep(250);
        }
        QVERIFY2(audited, "the automatic pause is not in the audit log");

        QVERIFY_OK(pause(*adminA_, QStringLiteral("flood"), false));
        QVERIFY(waitLink(*adminA_, QStringLiteral("flood"), [](const QJsonObject& l) { return !l.value("autoPaused").toBool() && !l.value("paused").toBool(); }, 5000));
        QVERIFY2(probe.open(server_.port(), &why) && probe.hello(&why), qPrintable(why));
        probe.close();
    }

    void blockServerCutsAndRefuses() {
        REQUIRE_ALL();

        Frame f = ask(*adminA_, MAGIC_PLEXUS_SERVER_BLOCK, MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE,
                      { {"fingerprint", fpB_.toUpper()}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("fingerprint").toString(), fpB_);

        // Kept as a link row, shown blocked; B is cut and turned away.
        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("blocked"), 8000, &last), qPrintable(describe(last)));
        const QJsonArray blocked = page(*adminA_).value("blockedServers").toArray();
        QCOMPARE(blocked.size(), 1);
        QCOMPARE(blocked.first().toObject().value("fingerprint").toString(), fpB_);
        QCOMPARE(blocked.first().toObject().value("alias").toString(), QStringLiteral("kestrel"));
        QVERIFY2(waitLink(*adminB_, QStringLiteral("syntagma"), [](const QJsonObject& l) { return l.value("state").toString() != "up"; }, 10000, &last),
                 qPrintable(describe(last)));
        QThread::msleep(2500);
        QVERIFY(linkNamed(page(*adminB_), QStringLiteral("syntagma")).value("state").toString() != QLatin1String("up"));

        // Nothing goes to it, and it cannot be added under another alias.
        QCOMPARE(enqueue(*adminA_, QStringLiteral("kestrel"), "to-blocked").payload.value("error").toString(), QStringLiteral("BLOCKED"));
        QCOMPARE(add(*adminA_, QStringLiteral("other"), addressOf(b_.port()), fpB_).payload.value("error").toString(), QStringLiteral("BLOCKED"));

        // Unblocked: up again. Unblocking twice finds nothing.
        f = ask(*adminA_, MAGIC_PLEXUS_SERVER_BLOCK, MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE, { {"fingerprint", fpB_}, {"blocked", false} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
        f = ask(*adminA_, MAGIC_PLEXUS_SERVER_BLOCK, MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE, { {"fingerprint", fpB_}, {"blocked", false} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));

        // A server not linked can be blocked too, and then not added.
        QByteArray stranger(32, '\0');
        randombytes_buf(stranger.data(), stranger.size());
        const QString strangerFp = QString::fromLatin1(stranger.toHex());
        QVERIFY_OK(ask(*adminA_, MAGIC_PLEXUS_SERVER_BLOCK, MAGIC_PLEXUS_SERVER_BLOCK_RESPONSE, { {"fingerprint", strangerFp}, {"blocked", true} }));
        QCOMPARE(add(*adminA_, QStringLiteral("aurora"), QStringLiteral("aurora.example.org"), strangerFp).payload.value("error").toString(),
                 QStringLiteral("BLOCKED"));
    }

    void removeClearsTheQueue() {
        REQUIRE_ALL();

        QVERIFY_OK(pause(*adminA_, QStringLiteral("kestrel"), true));
        for (int i = 1; i <= 3; ++i) QVERIFY_OK(enqueue(*adminA_, QStringLiteral("kestrel"), "doomed"));
        QVERIFY(waitLink(*adminA_, QStringLiteral("kestrel"), [](const QJsonObject& l) { return l.value("queued").toInt() == 3; }, 5000));

        QString why;
        const auto count = [&](const QString& sql) {
            const auto rows = server_.query(sql, &why);
            return rows.isEmpty() ? -1 : rows.first().value(0).toInt();
        };
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM plexus_queue q JOIN plexus_links l ON l.link_id = q.link_id WHERE l.alias = 'kestrel'")), 3);

        const Frame f = ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "kestrel"} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(linkNamed(page(*adminA_), QStringLiteral("kestrel")).isEmpty());
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM plexus_links WHERE alias = 'kestrel'")), 0);
        QCOMPARE(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "kestrel"} }).payload.value("error").toString(),
                 QStringLiteral("NOT_FOUND"));

        // Every row of the queue went with it; the other links' rows stay.
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM plexus_queue WHERE link_id NOT IN (SELECT link_id FROM plexus_links)")), 0);

        // Added again: a new queue, numbered from 1, which B (still holding its old link to A) takes all the same.
        const int before = bodiesFrom(*adminB_, fpA_).size();
        QVERIFY_OK(add(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB_));
        QJsonObject last;
        QVERIFY2(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 20000, &last), qPrintable(describe(last)));
        QCOMPARE(last.value("queued").toInt(), 0);
        QCOMPARE(enqueue(*adminA_, QStringLiteral("kestrel"), "anew").payload.value("seq").toInt(), 1);
        const QStringList got = awaitBodies(*adminB_, fpA_, before + 1);
        QVERIFY2(!got.isEmpty(), "nothing arrived");
        QCOMPARE(got.last(), QStringLiteral("anew"));
        QVERIFY(!got.contains("doomed"));
    }
};

QTEST_MAIN(TestProtocolPlexus)
#include "tst_protocol_plexus.moc"
