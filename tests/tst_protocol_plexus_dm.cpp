/**
 * @file tst_protocol_plexus_dm.cpp
 * @brief Cross-server DMs between real servers (17g-2a).
 *
 * One part of the protocol tests, against three servers of its own: A (the
 * part's server), B and C, every one with PLEXUS_TEST_HOOKS=1. A and B are
 * linked ("kestrel" on A, "syntagma" on B), B and C are linked, A and C are
 * not. Peers the test plays itself (support/PlexusFixture.h) stand in for a
 * server that loses an acknowledgement, sends an item twice, sends one for a
 * pair that never agreed to talk, contradicts its own key log, or has no
 * dm/v1 at all.
 *
 * What is checked: the linked servers members see and PEERS_CHANGED; a
 * lookup by name answers the same for a name nobody has and for a member who
 * takes no requests from other servers; the answer's key log proofs, the home
 * server's witness and both consistency proofs verify; strangers get no
 * one-time prekeys, and a fetch by id without a conversation is not found; a
 * request carrying the first message, its acceptance, messages and edits both
 * ways with the copies for each side's other devices, and an ending; a send
 * before acceptance; a device list change and keys made for a stale list; a
 * message waiting for its server to come back; a short life expiring, the
 * offline sender told at its next login; an acknowledgement lost, expired,
 * then delivered; a repeated item delivered once; the requests setting;
 * lookups rate limited; a forked head; a peer without dm/v1; and removing a
 * link taking its conversations with it.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include "src/crypto/KeyLogMath.h"

#include <QScopeGuard>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::FakeLinkPeer;

namespace keylog = synapsys::network::keylog;

namespace {
    /** @brief The test hook that sets the life of DM items on a server (server PlexusDmHandler.h). */
    constexpr quint32 kTestDmTtl = 0x001C00F2;
    constexpr quint32 kTestDmTtlResponse = 0x101C00F2;

    using Account = DmSide::Account;
}

/**
 * @class TestProtocolPlexusDm
 * @brief Three servers, A–B and B–C linked, and played peers.
 */
class TestProtocolPlexusDm : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusDm() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
    }

private:
    ExtraServer b_, c_;
    bool extrasUp_ = false;
    QString extrasWhy_;

    std::unique_ptr<ProtocolClient> adminA_, adminB_, adminC_;
    QString hexA_, hexB_, hexC_;    ///< Each server as the wire names it: its fingerprint, 64 hex digits.
    QByteArray keyB_;               ///< B's identity key.

    std::unique_ptr<DmSide> sideA_, sideB_, sideC_;
    Account alice_, bob_, carol_;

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

    static QString hexOf(const QString& formatted) { return QString(formatted).remove(QLatin1Char(':')).toLower(); }

    /** @brief Waits for a frame of @p magic that @p wanted accepts; others of that magic are let go. */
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

    /** @brief How many frames of @p magic that @p wanted accepts come in the next @p quietMs. */
    static int countWhere(ProtocolClient& c, quint32 magic, const std::function<bool(const QJsonObject&)>& wanted, int quietMs) {
        int n = 0;
        for (const Frame& f : c.collect(quietMs))
            if (f.magic == magic && wanted(f.payload)) ++n;
        return n;
    }

    static QJsonArray peers(ProtocolClient& c) {
        return ask(c, MAGIC_PLEXUS_PEERS_FETCH, MAGIC_PLEXUS_PEERS_FETCH_RESPONSE, {}).payload.value("servers").toArray();
    }

    static QJsonObject peerNamed(ProtocolClient& c, const QString& alias) {
        for (const QJsonValue& v : peers(c))
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    /** @brief Waits until the linked server @p alias, as a member sees it, satisfies @p wanted (a reconnect may flap a moment). */
    static bool waitPeer(ProtocolClient& c, const QString& alias, const std::function<bool(const QJsonObject&)>& wanted, int timeoutMs = 10000) {
        QElapsedTimer clock;
        clock.start();
        QJsonObject shown;
        do {
            shown = peerNamed(c, alias);
            if (wanted(shown)) return true;
            QThread::msleep(200);
        } while (clock.elapsed() < timeoutMs);
        qWarning().noquote() << "peer" << alias << "last seen as" << describe(shown);
        return false;
    }

    static Frame lookup(ProtocolClient& c, const QString& server, const QString& name, qint64 knownSize = 0) {
        return ask(c, MAGIC_PLEXUS_DM_LOOKUP, MAGIC_PLEXUS_DM_LOOKUP_RESPONSE, { {"server", server}, {"name", name}, {"knownSize", knownSize} });
    }

    static QJsonObject minus(QJsonObject o, const QStringList& keys) {
        for (const QString& k : keys) o.remove(k);
        return o;
    }

    bool setTtl(int seconds) {
        adminA_->forget();
        return ask(*adminA_, kTestDmTtl, kTestDmTtlResponse, { {"ttlSeconds", seconds} }).status == 0;
    }

    /** @brief A head as KeyLog::Head::toJson() has it, verified with @p serverKey. */
    static bool headSigned(const QByteArray& serverKey, const QJsonObject& sth) {
        const quint64 size = static_cast<quint64>(sth.value("size").toInteger());
        const QByteArray root = QByteArray::fromBase64(sth.value("root").toString().toLatin1());
        const qint64 ts = sth.value("timestamp").toString().toLongLong();
        const QByteArray sig = QByteArray::fromBase64(sth.value("signature").toString().toLatin1());
        const QByteArray message = synapsys::network::keyLogHeadMessage(serverKey, size, root, ts);
        return size > 0 && sig.size() == crypto_sign_BYTES
            && crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                           reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
                                           reinterpret_cast<const unsigned char*>(serverKey.constData())) == 0;
    }

    static QList<QByteArray> proofOf(const QJsonValue& v) {
        QList<QByteArray> out;
        for (const QJsonValue& h : v.toArray()) out << QByteArray::fromBase64(h.toString().toLatin1());
        return out;
    }

    /** @brief Runs alice's request (from @p a) to bob (@p b) and bob's acceptance; true once alice heard it. */
    bool establish(ProtocolClient& a, const Account& alice, ProtocolClient& b, const Account& bob, const QString& aliceServer,
                   const QString& bobServer) {
        a.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(bobServer, bob.userId, b.deviceId, false));
        Frame f;
        if (!awaitWhere(b, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice.userId; }, &f)) {
            qWarning() << "establish: no request reached the other side";
            return false;
        }
        b.send(MAGIC_DM_REQUEST_ACCEPT, { {"toServer", aliceServer}, {"toUserId", alice.userId}, {"toDeviceId", a.deviceId} });
        if (!awaitWhere(a, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, &f)) {
            qWarning() << "establish: no acceptance came back";
            return false;
        }
        return true;
    }

    /** @brief A played peer linked with A as @p alias, its hello done, announcing @p features. */
    bool playedPeer(FakeLinkPeer& peer, const QString& alias, const QStringList& features) {
        QString why;
        if (add(*adminA_, alias, QStringLiteral("127.0.0.1:9"), peer.fingerprint()).status != 0) return false;
        peer.setFeatures(features);
        if (!peer.open(server_.port(), &why) || !peer.hello(&why)) {
            qWarning().noquote() << "played peer" << alias << ":" << why;
            return false;
        }
        return waitState(*adminA_, alias, QStringLiteral("up"), 10000);
    }

    static QByteArray itemBody(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

    static QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }

    static QByteArray random(int n) {
        QByteArray out(n, '\0');
        randombytes_buf(out.data(), static_cast<size_t>(n));
        return out;
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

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
            {"CHAT_RATE_LIMIT", "200"},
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
        keyB_ = adminB_->serverIdentityKey();

        const QString fpA = page(*adminA_).value("ownFingerprint").toString();
        const QString fpB = page(*adminB_).value("ownFingerprint").toString();
        const QString fpC = page(*adminC_).value("ownFingerprint").toString();
        hexA_ = hexOf(fpA);
        hexB_ = hexOf(fpB);
        hexC_ = hexOf(fpC);

        // A–B and B–C, both ways; never A–C.
        const bool linked = add(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0
                         && add(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0
                         && add(*adminB_, QStringLiteral("basalt"), addressOf(c_.port()), fpC).status == 0
                         && add(*adminC_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0;
        if (!linked || !waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"))
            || !waitState(*adminC_, QStringLiteral("kestrel"), QStringLiteral("up"))) {
            extrasWhy_ = QStringLiteral("the links did not come up");
            return;
        }

        sideA_ = std::make_unique<DmSide>(server_.port(), [this](ProtocolClient& c) {
            Frame login;
            return loginOwner(c, &login) && login.status == 0;
        });
        sideB_ = std::make_unique<DmSide>(b_.port(), [this](ProtocolClient& c) { return b_.loginOwner(c, nullptr); });
        sideC_ = std::make_unique<DmSide>(c_.port(), [this](ProtocolClient& c) { return c_.loginOwner(c, nullptr); });
        if (!sideA_->registerAccount(QStringLiteral("alice"), &alice_) || !sideB_->registerAccount(QStringLiteral("bob"), &bob_)
            || !sideC_->registerAccount(QStringLiteral("carol"), &carol_)) {
            extrasWhy_ = QStringLiteral("the accounts could not be registered");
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

    void membersSeeTheLinkedServersAndAreToldOfChanges() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        a0.collect(300);

        // B, with its key, up and taking DMs; C is not linked with A and is not there.
        const QJsonArray servers = peers(a0);
        QCOMPARE(servers.size(), 1);
        const QJsonObject kestrel = servers.first().toObject();
        QCOMPARE(kestrel.value("alias").toString(), QStringLiteral("kestrel"));
        QCOMPARE(kestrel.value("fingerprint").toString(), hexB_);
        QCOMPARE(QByteArray::fromBase64(kestrel.value("serverKey").toString().toLatin1()), keyB_);
        QVERIFY(kestrel.value("up").toBool());
        QVERIFY(kestrel.value("dm").toBool());
        QVERIFY(!kestrel.value("logForked").toBool());

        // The operator pauses the link: every member is told, and sees it down; resumed, up again.
        a0.forget();
        QVERIFY(ask(*adminA_, MAGIC_PLEXUS_LINK_PAUSE, MAGIC_PLEXUS_LINK_PAUSE_RESPONSE, { {"alias", "kestrel"}, {"paused", true} }).status == 0);
        QVERIFY2(a0.await(MAGIC_PLEXUS_PEERS_CHANGED, nullptr, 8000), "a member was not told the linked servers changed");
        QVERIFY(!peerNamed(a0, QStringLiteral("kestrel")).value("up").toBool());
        QCOMPARE(lookup(a0, hexB_, QStringLiteral("anyone")).payload.value("status").toString(), QStringLiteral("unreachable"));

        a0.forget();
        QVERIFY(ask(*adminA_, MAGIC_PLEXUS_LINK_PAUSE, MAGIC_PLEXUS_LINK_PAUSE_RESPONSE, { {"alias", "kestrel"}, {"paused", false} }).status == 0);
        QVERIFY(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up")));
        QVERIFY(a0.await(MAGIC_PLEXUS_PEERS_CHANGED, nullptr, 8000));
        QVERIFY(waitPeer(a0, QStringLiteral("kestrel"), [](const QJsonObject& p) { return p.value("up").toBool(); }));

        // A server A has no link with is not linked, whoever links with both.
        const Frame toC = lookup(a0, hexC_, QStringLiteral("anyone"));
        QCOMPARE(toC.payload.value("status").toString(), QStringLiteral("notLinked"));
        QCOMPARE(toC.payload.value("server").toString(), hexC_);
    }

    void aLookupAnswersAloneForThoseThereAndAlikeForEveryoneElse() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, b0, c0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob_, 0, &why), qPrintable(why));

        // A member of B who takes no requests from other servers.
        Account shy;
        QVERIFY(sideB_->registerAccount(QStringLiteral("shy"), &shy));
        {
            ProtocolClient s0;
            QVERIFY2(sideB_->connect(s0, shy, 0, &why), qPrintable(why));
            const Frame set = ask(s0, MAGIC_PLEXUS_REQUESTS_SET, MAGIC_PLEXUS_REQUESTS_SET_RESPONSE, { {"mode", "off"} });
            QVERIFY2(set.status == 0, qPrintable(describe(set.payload)));
            QCOMPARE(set.payload.value("mode").toString(), QStringLiteral("off"));
            QCOMPARE(set.payload.value("profile").toString(), QStringLiteral("everyone"));
            const Frame profile = ask(s0, MAGIC_PLEXUS_REQUESTS_SET, MAGIC_PLEXUS_REQUESTS_SET_RESPONSE, { {"profile", "nobody"} });
            QVERIFY2(profile.status == 0, qPrintable(describe(profile.payload)));
            QCOMPARE(profile.payload.value("mode").toString(), QStringLiteral("off"));
            QCOMPARE(profile.payload.value("profile").toString(), QStringLiteral("nobody"));
            QCOMPARE(ask(s0, MAGIC_PLEXUS_REQUESTS_SET, MAGIC_PLEXUS_REQUESTS_SET_RESPONSE, { {"profile", "friends"} }).payload.value("error").toString(),
                     QStringLiteral("INVALID_FORMAT"));
        }
        {
            ProtocolClient s1;
            Frame login;
            QVERIFY(sideB_->login(s1, shy, &login));
            QCOMPARE(login.payload.value("plexusRequests").toString(), QStringLiteral("off"));
            QCOMPARE(login.payload.value("plexusProfile").toString(), QStringLiteral("nobody"));
        }

        const Frame found = lookup(a0, hexB_, bob_.user);
        QVERIFY2(found.status == 0, qPrintable(describe(found.payload)));
        QCOMPARE(found.payload.value("status").toString(), QStringLiteral("found"));
        QCOMPARE(found.payload.value("server").toString(), hexB_);
        QCOMPARE(found.payload.value("alias").toString(), QStringLiteral("kestrel"));
        QCOMPARE(found.payload.value("name").toString(), bob_.user);
        QCOMPARE(found.payload.value("userId").toString(), bob_.userId);
        QCOMPARE(found.payload.value("dhPublicKey").toString(), bob_.dhHex);
        QVERIFY(!found.payload.value("bundles").toArray().isEmpty());

        // Strangers get the signed prekey only, never a one-time prekey.
        for (const QJsonValue& part : found.payload.value("bundles").toArray()) {
            QVERIFY(part.toObject().contains("spk"));
            QVERIFY2(!part.toObject().contains("opk"), "a stranger was given a one-time prekey");
        }

        // Nobody by that name, and a member who takes no requests: one answer, byte for byte but the name asked.
        const Frame nobody = lookup(a0, hexB_, QStringLiteral("nobody%1").arg(QDateTime::currentMSecsSinceEpoch() % 1000000));
        const Frame off = lookup(a0, hexB_, shy.user);
        QCOMPARE(nobody.status, quint8(1));
        QCOMPARE(off.status, quint8(1));
        QCOMPARE(nobody.payload.value("status").toString(), QStringLiteral("notFound"));
        QCOMPARE(minus(nobody.payload, { "name" }), minus(off.payload, { "name" }));
        QCOMPARE(minus(off.payload, { "name" }).keys(), QStringList({ "alias", "server", "status" }));

        // B–C carries too: a member of C finds bob, through C's own link.
        QVERIFY2(sideC_->connect(c0, carol_, 0, &why), qPrintable(why));
        const QString fromC = peerNamed(c0, QStringLiteral("kestrel")).value("fingerprint").toString();
        QCOMPARE(fromC, hexB_);
        QCOMPARE(lookup(c0, hexB_, bob_.user).payload.value("status").toString(), QStringLiteral("found"));
    }

    void theProofsTheWitnessAndBothConsistencyProofsVerify() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));

        // The identity's leaf is in B's log under a head B signed.
        const Frame first = lookup(a0, hexB_, bob_.user);
        QVERIFY2(first.status == 0, qPrintable(describe(first.payload)));
        const QJsonObject log = first.payload.value("log").toObject();
        const QJsonObject h1 = log.value("sth").toObject();
        QVERIFY2(headSigned(keyB_, h1), "the head is not B's");
        const QByteArray leaf = keylog::identityLeaf(bob_.userId.toULongLong(), QByteArray::fromHex(bob_.dhHex.toLatin1()), bob_.signPub,
                                                     log.value("leafTimestamp").toString().toLongLong());
        QVERIFY2(keylog::verifyInclusion(static_cast<uint64_t>(log.value("index").toInteger()), static_cast<uint64_t>(h1.value("size").toInteger()),
                                         keylog::leafHash(leaf), proofOf(log.value("proof")),
                                         QByteArray::fromBase64(h1.value("root").toString().toLatin1())),
                 "the identity is not in B's log");

        // B's log grows; the next answer carries the home server's witness and proofs from it and from the head known.
        QVERIFY(sideB_->addDevice(bob_));
        QThread::msleep(1500);
        const qint64 known = h1.value("size").toInteger();
        const Frame second = lookup(a0, hexB_, bob_.user, known);
        QVERIFY2(second.status == 0, qPrintable(describe(second.payload)));
        const QJsonObject h2 = second.payload.value("log").toObject().value("sth").toObject();
        QVERIFY(headSigned(keyB_, h2));
        QVERIFY(h2.value("size").toInteger() > known);
        const QByteArray root1 = QByteArray::fromBase64(h1.value("root").toString().toLatin1());
        const QByteArray root2 = QByteArray::fromBase64(h2.value("root").toString().toLatin1());

        const QJsonObject consistency = second.payload.value("consistency").toObject();
        QCOMPARE(consistency.value("from").toInteger(), known);
        QCOMPARE(consistency.value("to").toInteger(), h2.value("size").toInteger());
        QVERIFY2(keylog::verifyConsistency(static_cast<uint64_t>(known), static_cast<uint64_t>(h2.value("size").toInteger()), root1, root2,
                                           proofOf(consistency.value("proof"))),
                 "the consistency proof from the known head does not verify");

        const QJsonObject witness = second.payload.value("witness").toObject().value("sth").toObject();
        QVERIFY2(headSigned(keyB_, witness), qPrintable(describe(second.payload)));
        const QJsonObject wc = second.payload.value("witnessConsistency").toObject();
        const qint64 ws = witness.value("size").toInteger();
        if (ws < h2.value("size").toInteger()) {
            QCOMPARE(wc.value("from").toInteger(), ws);
            QVERIFY2(keylog::verifyConsistency(static_cast<uint64_t>(ws), static_cast<uint64_t>(h2.value("size").toInteger()),
                                               QByteArray::fromBase64(witness.value("root").toString().toLatin1()), root2,
                                               proofOf(wc.value("proof"))),
                     "the witness consistency proof does not verify");
        } else {
            QCOMPARE(witness.value("root").toString(), h2.value("root").toString());
        }

        // The head A holds of B, asked for by a member: B's own signature on it.
        const Frame held = ask(a0, MAGIC_KEYLOG_HEAD, MAGIC_KEYLOG_HEAD_RESPONSE, { {"server", hexB_} });
        QVERIFY2(held.status == 0, qPrintable(describe(held.payload)));
        QVERIFY(headSigned(keyB_, held.payload.value("sth").toObject()));
        QCOMPARE(held.payload.value("server").toString(), hexB_);

        // And a consistency proof between two of B's heads, through A.
        const Frame proof = ask(a0, MAGIC_KEYLOG_CONSISTENCY, MAGIC_KEYLOG_CONSISTENCY_RESPONSE,
                                { {"server", hexB_}, {"from", known}, {"to", h2.value("size").toInteger()} });
        QVERIFY2(proof.status == 0, qPrintable(describe(proof.payload)));
        QVERIFY(keylog::verifyConsistency(static_cast<uint64_t>(known), static_cast<uint64_t>(h2.value("size").toInteger()), root1, root2,
                                          proofOf(proof.payload.value("proof"))));
    }

    void aFetchByIdWithoutAConversationIsNotFound() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));

        // Alice and bob have no conversation: nothing by id, the same as for an id nobody has.
        for (const auto& [magic, answer] : { std::make_pair(MAGIC_PREKEY_BUNDLE_REQUEST, MAGIC_PREKEY_BUNDLE_RESPONSE),
                                             std::make_pair(MAGIC_DM_IDENTITY_REQUEST, MAGIC_DM_IDENTITY_RESPONSE),
                                             std::make_pair(MAGIC_DEVICE_LIST_FETCH, MAGIC_DEVICE_LIST_FETCH_RESPONSE) }) {
            const Frame known = ask(a0, magic, answer, { {"server", hexB_}, {"userId", bob_.userId} });
            const Frame unknown = ask(a0, magic, answer, { {"server", hexB_}, {"userId", QStringLiteral("987654321987")} });
            QCOMPARE(known.status, quint8(1));
            QCOMPARE(known.payload.value("error").toString(), QStringLiteral("NOT_FOUND"));
            QCOMPARE(known.payload.value("server").toString(), hexB_);
            QCOMPARE(minus(known.payload, { "userId" }), minus(unknown.payload, { "userId" }));
        }

        // A frame naming a server where the frame says none goes: refused as malformed, never read as local.
        const Frame both = ask(a0, MAGIC_PREKEY_BUNDLE_REQUEST, MAGIC_PREKEY_BUNDLE_RESPONSE,
                               { {"server", hexB_}, {"toServer", hexB_}, {"userId", bob_.userId} });
        QCOMPARE(both.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
    }

    void aRequestCarriesTheFirstMessageThenMessagesEditsAndAnEndGoBothWays() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, a1, b0, b1;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(a1, alice_, 1, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob_, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b1, bob_, 1, &why), qPrintable(why));
        for (auto* c : { &a0, &a1, &b0, &b1 }) c->collect(500);

        // The request to each of bob's devices carries the first message, keyed to all of them and to alice's other device.
        QString firstId;
        const QJsonObject first = DmSide::firstMessage(alice_, a0.deviceId, bob_, QStringLiteral("Zmlyc3Q="), &firstId);
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, bob_.userId, b0.deviceId, false, first));
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, bob_.userId, b1.deviceId, false, first));

        for (ProtocolClient* b : { &b0, &b1 }) {
            Frame f;
            QVERIFY2(awaitWhere(*b, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice_.userId; }, &f),
                     "a device of bob got no request");
            QCOMPARE(f.payload.value("fromServer").toString(), hexA_);
            QCOMPARE(f.payload.value("alias").toString(), QStringLiteral("syntagma"));
            QCOMPARE(f.payload.value("fromName").toString(), alice_.user);
            QCOMPARE(f.payload.value("toDeviceId").toString(), b->deviceId);
            const QJsonObject carried = f.payload.value("first").toObject();
            QCOMPARE(carried.value("sendId").toString(), firstId);
            QCOMPARE(carried.value("body").toObject().value("ciphertext").toString(), QStringLiteral("Zmlyc3Q="));
            QCOMPARE(carried.value("key").toObject().value("deviceId").toString(), b->deviceId);
        }

        // Alice's other device has its copy, once; the sending device hears it was delivered.
        Frame copy;
        QVERIFY(awaitWhere(a1, MAGIC_DM_MESSAGE_SENT_COPY, [&](const QJsonObject& o) { return o.value("sendId").toString() == firstId; }, &copy));
        QCOMPARE(copy.payload.value("toServer").toString(), hexB_);
        QCOMPARE(copy.payload.value("toUserId").toString(), bob_.userId);
        QCOMPARE(countWhere(a1, MAGIC_DM_MESSAGE_SENT_COPY, [&](const QJsonObject& o) { return o.value("sendId").toString() == firstId; }, 1000), 0);
        Frame status;
        QVERIFY2(awaitWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) { return o.value("sendId").toString() == firstId; }, &status),
                 "no delivered status for the first message");
        QCOMPARE(status.payload.value("state").toString(), QStringLiteral("delivered"));
        QCOMPARE(status.payload.value("toServer").toString(), hexB_);
        QCOMPARE(status.payload.value("toUserId").toString(), bob_.userId);

        // Before bob accepts, nothing more goes.
        QString early;
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexB_, bob_, QStringLiteral("ZWFybHk="), &early));
        Frame refused;
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &refused));
        QCOMPARE(refused.status, quint8(1));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("NO_DM_SESSION"));
        QCOMPARE(refused.payload.value("sendId").toString(), early);
        QCOMPARE(refused.payload.value("toServer").toString(), hexB_);

        // Bob accepts on one device.
        b0.send(MAGIC_DM_REQUEST_ACCEPT, { {"toServer", hexA_}, {"toUserId", alice_.userId}, {"toDeviceId", a0.deviceId} });
        Frame accepted;
        QVERIFY2(awaitWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob_.userId; },
                            &accepted), "alice was not told bob accepted");
        QCOMPARE(accepted.payload.value("fromServer").toString(), hexB_);
        QCOMPARE(accepted.payload.value("alias").toString(), QStringLiteral("kestrel"));
        QCOMPARE(accepted.payload.value("fromName").toString(), bob_.user);

        // Alice to bob: answered queued at once, then both of bob's devices, alice's copy, and delivered.
        QString m1;
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexB_, bob_, QStringLiteral("bTE="), &m1));
        Frame queued;
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued));
        QVERIFY2(queued.status == 0, qPrintable(describe(queued.payload)));
        QVERIFY(queued.payload.value("queued").toBool());
        QCOMPARE(queued.payload.value("sendId").toString(), m1);
        for (ProtocolClient* b : { &b0, &b1 }) {
            Frame got;
            QVERIFY2(awaitWhere(*b, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == m1; }, &got),
                     "a device of bob did not get the message");
            QCOMPARE(got.payload.value("fromServer").toString(), hexA_);
            QCOMPARE(got.payload.value("fromUserId").toString(), alice_.userId);
            QCOMPARE(got.payload.value("body").toObject().value("ciphertext").toString(), QStringLiteral("bTE="));
            QCOMPARE(got.payload.value("key").toObject().value("deviceId").toString(), b->deviceId);
        }
        QVERIFY(awaitWhere(a1, MAGIC_DM_MESSAGE_SENT_COPY, [&](const QJsonObject& o) { return o.value("sendId").toString() == m1; }, nullptr));
        QVERIFY(awaitWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == m1 && o.value("state").toString() == QLatin1String("delivered");
        }, nullptr));

        // Bob to alice, the other way.
        QString m2;
        b0.forget();
        b0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(bob_, b0.deviceId, hexA_, alice_, QStringLiteral("bTI="), &m2));
        QVERIFY(b0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued) && queued.status == 0);
        for (ProtocolClient* a : { &a0, &a1 }) {
            Frame got;
            QVERIFY(awaitWhere(*a, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == m2; }, &got));
            QCOMPARE(got.payload.value("fromServer").toString(), hexB_);
            QCOMPARE(got.payload.value("fromUserId").toString(), bob_.userId);
        }
        QVERIFY(awaitWhere(b1, MAGIC_DM_MESSAGE_SENT_COPY, [&](const QJsonObject& o) { return o.value("sendId").toString() == m2; }, nullptr));

        // An edit: bob's devices get the changed message, alice's other device its copy.
        QString e1;
        QJsonObject edit = DmSide::remoteMessage(alice_, a0.deviceId, hexB_, bob_, QStringLiteral("ZWRpdA=="), &e1);
        edit.insert("messageId", "m1");
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_EDIT, edit);
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued));
        QVERIFY2(queued.status == 0, qPrintable(describe(queued.payload)));
        QCOMPARE(queued.payload.value("messageId").toString(), QStringLiteral("m1"));
        Frame edited;
        QVERIFY(awaitWhere(b0, MAGIC_DM_MESSAGE_EDIT_RECEIVE, [&](const QJsonObject& o) { return o.value("messageId").toString() == QLatin1String("m1"); },
                           &edited));
        QCOMPARE(edited.payload.value("fromServer").toString(), hexA_);
        QVERIFY(awaitWhere(a1, MAGIC_DM_MESSAGE_SENT_COPY, [&](const QJsonObject& o) { return o.value("edit").toString() == QLatin1String("m1"); }, nullptr));

        // Bob ends it: alice's devices hear, and so does bob's other device.
        b0.send(MAGIC_DM_SESSION_END, { {"toServer", hexA_}, {"toUserId", alice_.userId} });
        for (ProtocolClient* a : { &a0, &a1 }) {
            Frame ended;
            QVERIFY2(awaitWhere(*a, MAGIC_DM_SESSION_END, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob_.userId; }, &ended),
                     "a device of alice did not hear the ending");
            QCOMPARE(ended.payload.value("fromServer").toString(), hexB_);
        }
        Frame sibling;
        QVERIFY(awaitWhere(b1, MAGIC_DM_SESSION_END, [&](const QJsonObject& o) { return o.value("toUserId").toString() == alice_.userId; }, &sibling));
        QCOMPARE(sibling.payload.value("toServer").toString(), hexA_);

        // Ended: no more sends.
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexB_, bob_, QStringLiteral("bGF0ZQ==")));
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("NO_DM_SESSION"));
    }

    void aListChangeReachesThePeerAndKeysForAStaleListAreRefused() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob_, 0, &why), qPrintable(why));
        QVERIFY(establish(a0, alice_, b0, bob_, hexA_, hexB_));

        // A device of bob's more: alice hears of it through her own server.
        const quint32 before = bob_.version;
        a0.forget();
        QVERIFY(sideB_->addDevice(bob_));
        Frame changed;
        QVERIFY2(awaitWhere(a0, MAGIC_DEVICE_LIST_CHANGED, [&](const QJsonObject& o) { return o.value("userId").toString() == bob_.userId; }, &changed),
                 "alice was not told bob's list changed");
        QCOMPARE(changed.payload.value("server").toString(), hexB_);
        QCOMPARE(changed.payload.value("alias").toString(), QStringLiteral("kestrel"));
        QCOMPARE(changed.payload.value("version").toInteger(), static_cast<qint64>(bob_.version));

        // Keys made for the list before: queued at home, refused by bob's server with the list it has now.
        Account stale = bob_;
        stale.version = before;
        QString sendId;
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexB_, stale, QStringLiteral("c3RhbGU="), &sendId));
        Frame queued;
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued) && queued.status == 0);
        Frame status;
        QVERIFY2(awaitWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId; }, &status),
                 "no status for keys made for a stale list");
        QCOMPARE(status.payload.value("state").toString(), QStringLiteral("refused"));
        QCOMPARE(status.payload.value("error").toString(), QStringLiteral("DEVICES_CHANGED"));
        QCOMPARE(status.payload.value("listVersion").toInteger(), static_cast<qint64>(bob_.version));
    }

    void aMessageWaitsForItsServerAndArrivesWhenItIsBack() {
        REQUIRE_ALL();
        QString why;

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));

        // B goes down; the conversation from the case before stands.
        b_.fixture().stopKeepingDatabases();
        adminB_.reset();
        QVERIFY(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("connecting"), 20000)
                || waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("unreachable"), 5000));

        QString sendId;
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexB_, bob_, QStringLiteral("d2FpdGVk"), &sendId));
        Frame queued;
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued));
        QVERIFY2(queued.status == 0 && queued.payload.value("queued").toBool(), qPrintable(describe(queued.payload)));

        // Back: the link comes up again, the item goes, bob finds it waiting, alice hears it was delivered.
        QVERIFY2(b_.fixture().restart(&why), qPrintable(why));
        adminB_ = std::make_unique<ProtocolClient>();
        QVERIFY(b_.loginOwner(*adminB_, nullptr));
        QVERIFY(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 30000));
        QVERIFY2(awaitWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId && o.value("state").toString() == QLatin1String("delivered");
        }, nullptr, 30000), "no delivered status after the server came back");

        ProtocolClient b0;
        QVERIFY2(sideB_->connect(b0, bob_, 0, &why), qPrintable(why));
        QVERIFY2(awaitWhere(b0, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId; }, nullptr),
                 "bob did not find the message held for him");
    }

    void aShortLifeExpiresAndTheOfflineSenderIsToldAtItsNextLogin() {
        REQUIRE_ALL();
        QString why;

        QVERIFY(setTtl(3));
        b_.fixture().stopKeepingDatabases();
        adminB_.reset();

        // Whatever happens here, B comes back and the life of items is the queue's own again, for the cases after.
        const auto back = qScopeGuard([&] {
            setTtl(0);
            QString restartWhy;
            if (!b_.fixture().serverStillRunning() && b_.fixture().restart(&restartWhy)) {
                adminB_ = std::make_unique<ProtocolClient>();
                b_.loginOwner(*adminB_, nullptr);
                waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"), 30000);
            }
        });

        QString sendId;
        {
            ProtocolClient a0;
            QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
            a0.forget();
            a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexB_, bob_, QStringLiteral("ZXhwaXJlZA=="), &sendId));
            Frame queued;
            QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued) && queued.status == 0);
        }

        // Alice is offline when it expires: the status waits in her mailbox.
        QThread::msleep(6500);
        ProtocolClient again;
        QVERIFY2(sideA_->connect(again, alice_, 0, &why), qPrintable(why));
        Frame status;
        QVERIFY2(awaitWhere(again, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId; }, &status),
                 qPrintable(QStringLiteral("the expiry was not held for the offline sender; server A said:\n%1").arg(server_.serverOutput().right(3000))));
        QCOMPARE(status.payload.value("state").toString(), QStringLiteral("expired"));
        QVERIFY(status.payload.contains("mailboxId"));
    }

    void aLostAcknowledgementIsExpiredThenDeliveredAndARepeatedItemIsDeliveredOnce() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer fern;
        QVERIFY(playedPeer(fern, QStringLiteral("fernhill"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1") }));
        const QString hexF = hexOf(fern.fingerprint());
        const QString remoteUser = QStringLiteral("9001");
        const QString remoteDevice = QString(32, QLatin1Char('d'));

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));

        // Alice asks the played server's person; it accepts.
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexF, remoteUser, remoteDevice, false));
        FakeLinkPeer::ReceivedItem req;
        QVERIFY2(fern.awaitItem(QStringLiteral("dm/req/v1"), &req), "the request did not reach the played server");
        quint64 seq = 1;
        fern.sendItem(seq++, QStringLiteral("dm/accept/v1"),
                      itemBody({ {"id", b64(random(16))}, {"fromUserId", remoteUser}, {"fromName", "fernuser"},
                                 {"fromDeviceId", remoteDevice}, {"toUserId", alice_.userId}, {"toDeviceId", a0.deviceId} }), true);
        Frame fernAccept;
        QVERIFY(awaitWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromServer").toString() == hexF; }, &fernAccept));
        QCOMPARE(fernAccept.payload.value("fromName").toString(), QStringLiteral("fernuser"));

        // A message the played server takes but never acknowledges: the connection drops, and it expires.
        QVERIFY(setTtl(3));
        Account remote;
        remote.userId = remoteUser;
        remote.listed = { remoteDevice };
        remote.withSpk = { remoteDevice };
        remote.version = 1;
        QString sendId;
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexF, remote, QStringLiteral("bG9zdA=="), &sendId));
        FakeLinkPeer::ReceivedItem msg;
        QVERIFY2(fern.awaitItem(QStringLiteral("dm/msg/v1"), &msg, 10000, nullptr, false), "the message did not reach the played server");
        fern.close();
        Frame status;
        QVERIFY2(awaitWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId && o.value("state").toString() == QLatin1String("expired");
        }, &status, 15000), "the message never expired");
        QVERIFY(setTtl(0));

        // It had arrived after all: the done that comes later clears it.
        QVERIFY2(fern.open(server_.port(), &why) && fern.hello(&why), qPrintable(why));
        fern.sendItem(seq++, QStringLiteral("dm/done/v1"),
                      itemBody({ {"id", b64(random(16))},
                                 {"receipts", QJsonArray{ QJsonObject{ {"sendId", sendId}, {"fromUserId", alice_.userId}, {"toUserId", remoteUser} } }} }),
                      true);
        QVERIFY2(awaitWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId && o.value("state").toString() == QLatin1String("delivered");
        }, nullptr), "the late done did not say delivered");

        // A receipt for that send again, or for a send this server never queued, becomes no status at all.
        const QString madeUp = b64(random(16));
        for (const QString& id : { sendId, madeUp })
            fern.sendItem(seq++, QStringLiteral("dm/done/v1"),
                          itemBody({ {"id", b64(random(16))},
                                     {"receipts", QJsonArray{ QJsonObject{ {"sendId", id}, {"fromUserId", alice_.userId}, {"toUserId", remoteUser} } }} }));
        QCOMPARE(countWhere(a0, MAGIC_PLEXUS_DM_STATUS, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId || o.value("sendId").toString() == madeUp;
        }, 2500), 0);

        // The same item twice (its acknowledgement lost on the way): held once, for each of alice's devices.
        a0.close();
        const QString repeatedSend = b64(random(16));
        QJsonArray keys;
        for (const QString& d : DmSide::reachable(alice_)) keys.append(DmSide::keyEntry(d, false));
        const QByteArray repeated = itemBody({ {"id", b64(random(16))}, {"sendId", repeatedSend}, {"fromUserId", remoteUser},
                                               {"fromDeviceId", remoteDevice}, {"toUserId", alice_.userId},
                                               {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                                               {"body", QJsonObject{ {"ciphertext", "dHdpY2U="}, {"nonce", DmSide::randomB64(24)} }},
                                               {"keys", keys}, {"listVersion", static_cast<qint64>(alice_.version)} });
        fern.sendItem(seq++, QStringLiteral("dm/msg/v1"), repeated);
        fern.sendItem(seq++, QStringLiteral("dm/msg/v1"), repeated);
        FakeLinkPeer::ReceivedItem done;
        QVERIFY2(fern.awaitItem(QStringLiteral("dm/done/v1"), &done), "no done for the repeated message");
        QVERIFY(QString::fromUtf8(done.body).contains(repeatedSend));
        fern.takeItems(1500);
        const auto rows = server_.query(QStringLiteral("SELECT COUNT(*) FROM dm_message_mailbox WHERE send_id = '%1'").arg(repeatedSend));
        QVERIFY(!rows.isEmpty());
        QCOMPARE(rows.first().value(0).toInt(), static_cast<int>(keys.size()));

        ProtocolClient back;
        QVERIFY2(sideA_->connect(back, alice_, 0, &why), qPrintable(why));
        QCOMPARE(countWhere(back, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == repeatedSend; }, 2500), 1);

        ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "fernhill"} });
    }

    void anItemForAPairThatNeverAcceptedIsNotDelivered() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer heron;
        QVERIFY(playedPeer(heron, QStringLiteral("heron"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1") }));

        Account dave;
        QVERIFY(sideA_->registerAccount(QStringLiteral("dave"), &dave));
        ProtocolClient d0;
        QVERIFY2(sideA_->connect(d0, dave, 0, &why), qPrintable(why));
        d0.collect(300);

        const QString sendId = b64(random(16));
        heron.sendItem(1, QStringLiteral("dm/msg/v1"),
                       itemBody({ {"id", b64(random(16))}, {"sendId", sendId}, {"fromUserId", "4242"},
                                  {"fromDeviceId", QString(32, QLatin1Char('e'))}, {"toUserId", dave.userId},
                                  {"timestamp", "1"}, {"body", QJsonObject{ {"ciphertext", "eA=="}, {"nonce", DmSide::randomB64(24)} }},
                                  {"keys", QJsonArray{ DmSide::keyEntry(d0.deviceId, false) }}, {"listVersion", static_cast<qint64>(dave.version)} }),
                       true);

        // Nothing for dave; the played server is told no.
        FakeLinkPeer::ReceivedItem refused;
        QVERIFY2(heron.awaitItem(QStringLiteral("dm/refused/v1"), &refused), "no refusal came back");
        const QJsonObject r = QJsonDocument::fromJson(refused.body).object();
        QCOMPARE(r.value("error").toString(), QStringLiteral("NO_DM_SESSION"));
        QCOMPARE(r.value("sendId").toString(), sendId);
        QCOMPARE(countWhere(d0, MAGIC_DM_MESSAGE_RECEIVE, [](const QJsonObject&) { return true; }, 1500), 0);

        ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "heron"} });
    }

    void requestsOffDropsWhatStrangersSend() {
        REQUIRE_ALL();
        QString why;

        Account quiet;
        QVERIFY(sideB_->registerAccount(QStringLiteral("quiet"), &quiet));
        ProtocolClient q0, a0;
        QVERIFY2(sideB_->connect(q0, quiet, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QCOMPARE(lookup(a0, hexB_, quiet.user).payload.value("status").toString(), QStringLiteral("found"));

        QVERIFY(ask(q0, MAGIC_PLEXUS_REQUESTS_SET, MAGIC_PLEXUS_REQUESTS_SET_RESPONSE, { {"mode", "off"} }).status == 0);
        QCOMPARE(lookup(a0, hexB_, quiet.user).payload.value("status").toString(), QStringLiteral("notFound"));

        // A request sent anyway (a client that ignores not found) reaches nobody.
        q0.collect(300);
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, quiet.userId, q0.deviceId, false));
        QCOMPARE(countWhere(q0, MAGIC_DM_REQUEST, [](const QJsonObject&) { return true; }, 3000), 0);

        // Linked again: found again.
        QVERIFY(ask(q0, MAGIC_PLEXUS_REQUESTS_SET, MAGIC_PLEXUS_REQUESTS_SET_RESPONSE, { {"mode", "linked"} }).status == 0);
        QCOMPARE(lookup(a0, hexB_, quiet.user).payload.value("status").toString(), QStringLiteral("found"));
        QCOMPARE(ask(q0, MAGIC_PLEXUS_REQUESTS_SET, MAGIC_PLEXUS_REQUESTS_SET_RESPONSE, { {"mode", "friends"} }).payload.value("error").toString(),
                 QStringLiteral("INVALID_FORMAT"));
    }

    void lookupsAreLimitedPerRemoteAccount() {
        REQUIRE_ALL();
        QString why;

        Account erin;
        QVERIFY(sideA_->registerAccount(QStringLiteral("erin"), &erin));
        ProtocolClient e0;
        QVERIFY2(sideA_->connect(e0, erin, 0, &why), qPrintable(why));

        // Twenty an hour from one person at B; the next is answered rateLimited.
        for (int i = 0; i < 20; ++i) {
            const Frame f = lookup(e0, hexB_, QStringLiteral("ghost%1x%2").arg(i).arg(QDateTime::currentMSecsSinceEpoch() % 100000));
            QVERIFY2(f.payload.value("status").toString() == QLatin1String("notFound"), qPrintable(describe(f.payload)));
        }
        const Frame over = lookup(e0, hexB_, bob_.user);
        QCOMPARE(over.payload.value("status").toString(), QStringLiteral("rateLimited"));
    }

    void madeUpDevicesTellNothingAboutWhoExists() {
        REQUIRE_ALL();
        QString why;

        Account prober, target;
        QVERIFY(sideA_->registerAccount(QStringLiteral("prober"), &prober));
        QVERIFY(sideB_->registerAccount(QStringLiteral("target"), &target));
        ProtocolClient p0, t0;
        QVERIFY2(sideA_->connect(p0, prober, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(t0, target, 0, &why), qPrintable(why));
        t0.collect(300);

        // A request with a first message to a device nobody has: once for a member who exists, once for an id nobody has.
        const QString madeUpDevice = DmSide::randomHex(16);
        QString toReal, toNobody;
        Account nobody = target;
        nobody.userId = QStringLiteral("987654321987");
        p0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, target.userId, madeUpDevice, false,
                                                        DmSide::firstMessage(prober, p0.deviceId, target, QStringLiteral("cmVhbA=="), &toReal)));
        p0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, nobody.userId, madeUpDevice, false,
                                                        DmSide::firstMessage(prober, p0.deviceId, nobody, QStringLiteral("bm9ib2R5"), &toNobody)));

        // The same for both: nothing comes back, no status, no listVersion; and the member sees nothing either.
        const QVector<Frame> heard = p0.collect(5000);
        for (const Frame& f : heard)
            QVERIFY2(!(f.magic == MAGIC_PLEXUS_DM_STATUS || f.magic == MAGIC_ERROR)
                         || (f.payload.value("sendId").toString() != toReal && f.payload.value("sendId").toString() != toNobody
                             && f.payload.value("toUserId").toString() != target.userId && f.payload.value("toUserId").toString() != nobody.userId),
                     qPrintable(describe(f.payload)));
        QCOMPARE(countWhere(t0, MAGIC_DM_REQUEST, [](const QJsonObject&) { return true; }, 500), 0);
    }

    // Protocol 62 (17g-3b): a remote request canceled by its sender is gone on both servers; the accept that finds it gone
    // is told NO_REQUEST with toServer; another device of the same person accepting a pair accepted already hears nothing.
    void anAcceptAfterARemoteCancelIsToldNoRequest() {
        REQUIRE_ALL();
        QString why;

        Account cat, dan;
        QVERIFY(sideA_->registerAccount(QStringLiteral("cat"), &cat));
        QVERIFY(sideB_->registerAccount(QStringLiteral("dan"), &dan));
        ProtocolClient a0, d0, d1;
        QVERIFY2(sideA_->connect(a0, cat, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(d0, dan, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(d1, dan, 1, &why), qPrintable(why));
        for (auto* c : { &a0, &d0, &d1 }) c->collect(500);

        // Asked, then canceled: dan's devices hear the END; his accept is told NO_REQUEST, naming cat's server.
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, dan.userId, d0.deviceId, false));
        QVERIFY(awaitWhere(d0, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == cat.userId; }, nullptr));
        a0.send(MAGIC_DM_SESSION_END, { {"toServer", hexB_}, {"toUserId", dan.userId} });
        QVERIFY2(awaitWhere(d0, MAGIC_DM_SESSION_END, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == cat.userId; },
                            nullptr, 15000), "the cancel never reached the person asked");
        d0.forget();
        d0.send(MAGIC_DM_REQUEST_ACCEPT, { {"toServer", hexA_}, {"toUserId", cat.userId}, {"toDeviceId", a0.deviceId} });
        Frame refused;
        QVERIFY2(awaitWhere(d0, MAGIC_ERROR, [&](const QJsonObject& o) { return o.value("toUserId").toString() == cat.userId; }, &refused),
                 "an accept with no request left was not answered");
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("NO_REQUEST"));
        QCOMPARE(refused.payload.value("toServer").toString(), hexA_);
        QCOMPARE(countWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == dan.userId; },
                            1500), 0);

        // Asked again and accepted on d0: d1's accept for the same pair gets no answer.
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, dan.userId, d0.deviceId, false));
        QVERIFY(awaitWhere(d0, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == cat.userId; }, nullptr));
        d0.send(MAGIC_DM_REQUEST_ACCEPT, { {"toServer", hexA_}, {"toUserId", cat.userId}, {"toDeviceId", a0.deviceId} });
        QVERIFY(awaitWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == dan.userId; }, nullptr));
        d1.forget();
        d1.send(MAGIC_DM_REQUEST_ACCEPT, { {"toServer", hexA_}, {"toUserId", cat.userId}, {"toDeviceId", a0.deviceId} });
        QCOMPARE(countWhere(d1, MAGIC_ERROR, [&](const QJsonObject& o) { return o.value("toUserId").toString() == cat.userId; }, 1500), 0);
    }

    void crossingRequestsMeetAndAreAcceptedOnBothSides() {
        REQUIRE_ALL();
        QString why;

        Account ann, ben;
        QVERIFY(sideA_->registerAccount(QStringLiteral("ann"), &ann));
        QVERIFY(sideB_->registerAccount(QStringLiteral("ben"), &ben));
        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, ann, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, ben, 0, &why), qPrintable(why));

        // Each asks the other: the two requests meet.
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexB_, ben.userId, b0.deviceId, false));
        QVERIFY(awaitWhere(b0, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == ann.userId; }, nullptr));
        b0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(hexA_, ann.userId, a0.deviceId, false));
        QVERIFY(awaitWhere(a0, MAGIC_DM_REQUEST, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == ben.userId; }, nullptr));

        // Accepted on both servers, without either answering.
        const auto stateOn = [](ServerFixture& server, const QString& local) {
            const auto rows = server.query(QStringLiteral("SELECT state FROM dm_remote_sessions WHERE local_user_id = %1").arg(local));
            return rows.isEmpty() ? QString() : rows.first().value(0).toString();
        };
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 8000 && (stateOn(server_, ann.userId) != QLatin1String("accepted")
                                          || stateOn(b_.fixture(), ben.userId) != QLatin1String("accepted")))
            QThread::msleep(200);
        QCOMPARE(stateOn(server_, ann.userId), QStringLiteral("accepted"));
        QCOMPARE(stateOn(b_.fixture(), ben.userId), QStringLiteral("accepted"));

        // And messages go both ways.
        QString m;
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(ann, a0.deviceId, hexB_, ben, QStringLiteral("bWVldA=="), &m));
        Frame queued;
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued));
        QVERIFY2(queued.status == 0, qPrintable(describe(queued.payload)));
        QVERIFY(awaitWhere(b0, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == m; }, nullptr));
        b0.forget();
        b0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(ben, b0.deviceId, hexA_, ann, QStringLiteral("YmFjaw=="), &m));
        QVERIFY(b0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &queued) && queued.status == 0);
        QVERIFY(awaitWhere(a0, MAGIC_DM_MESSAGE_RECEIVE, [&](const QJsonObject& o) { return o.value("sendId").toString() == m; }, nullptr));
    }

    void aForkedHeadIsKeptAsEvidenceAndRefusesKeyFetches() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer aurora;
        QVERIFY(playedPeer(aurora, QStringLiteral("aurora"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1") }));
        const QString hexG = hexOf(aurora.fingerprint());

        // Two heads of one size, two roots, both signed by it.
        const auto head = [&](const QByteArray& root) {
            const qint64 ts = QDateTime::currentMSecsSinceEpoch();
            const QByteArray sig = aurora.signAsServer(synapsys::network::keyLogHeadMessage(aurora.publicKey(), 3, root, ts));
            return QJsonObject{ {"size", 3}, {"root", b64(root)}, {"timestamp", QString::number(ts)}, {"signature", b64(sig)} };
        };
        aurora.sendItem(1, QStringLiteral("keylog/head/v1"), itemBody({ {"id", b64(random(16))}, {"sth", head(random(32))} }), true);
        QThread::msleep(500);

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY(!peerNamed(a0, QStringLiteral("aurora")).value("logForked").toBool());
        a0.forget();
        aurora.sendItem(2, QStringLiteral("keylog/head/v1"), itemBody({ {"id", b64(random(16))}, {"sth", head(random(32))} }));

        QVERIFY2(a0.await(MAGIC_PLEXUS_PEERS_CHANGED, nullptr, 8000), "members were not told of the fork");
        QJsonObject shown;
        QElapsedTimer clock;
        clock.start();
        do {
            shown = peerNamed(a0, QStringLiteral("aurora"));
            if (shown.value("logForked").toBool()) break;
            QThread::msleep(200);
        } while (clock.elapsed() < 8000);
        QVERIFY2(shown.value("logForked").toBool(), qPrintable(describe(shown)));

        // Key fetches and lookups there are refused from now on.
        QCOMPARE(lookup(a0, hexG, QStringLiteral("someone")).payload.value("status").toString(), QStringLiteral("logForked"));
        QCOMPARE(ask(a0, MAGIC_PREKEY_BUNDLE_REQUEST, MAGIC_PREKEY_BUNDLE_RESPONSE, { {"server", hexG}, {"userId", "5"} }).payload.value("error").toString(),
                 QStringLiteral("PEER_LOG_FORKED"));

        // Both heads kept as evidence, and the operator's audit log has it.
        const auto rows = server_.query(QStringLiteral("SELECT COUNT(*) FROM plexus_peer_heads h JOIN plexus_links l ON l.link_id = h.link_id "
                                                       "WHERE l.alias = 'aurora' AND h.role IN ('fork_held', 'fork_heard')"));
        QVERIFY(!rows.isEmpty());
        QCOMPARE(rows.first().value(0).toInt(), 2);
        Frame log;
        adminA_->forget();
        QVERIFY(auditPage(*adminA_, { {"action", "plexus.peer_log_forked"} }, &log));
        QVERIFY2(!log.payload.value("entries").toArray().isEmpty(), qPrintable(describe(log.payload)));

        ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "aurora"} });
    }

    void aPeerWithoutDmIsNotSupported() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer quarry;
        QVERIFY(playedPeer(quarry, QStringLiteral("quarry"), { QStringLiteral("link/v1") }));
        const QString hexQ = hexOf(quarry.fingerprint());

        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        const QJsonObject shown = peerNamed(a0, QStringLiteral("quarry"));
        QVERIFY(shown.value("up").toBool());
        QVERIFY(!shown.value("dm").toBool());

        QCOMPARE(lookup(a0, hexQ, QStringLiteral("someone")).payload.value("status").toString(), QStringLiteral("notSupported"));
        QCOMPARE(ask(a0, MAGIC_DM_IDENTITY_REQUEST, MAGIC_DM_IDENTITY_RESPONSE, { {"server", hexQ}, {"userId", "5"} }).payload.value("error").toString(),
                 QStringLiteral("NOT_SUPPORTED"));
        Account nobody;
        nobody.userId = QStringLiteral("5");
        a0.forget();
        a0.send(MAGIC_DM_MESSAGE_SEND, DmSide::remoteMessage(alice_, a0.deviceId, hexQ, nobody, QStringLiteral("eA==")));
        Frame refused;
        QVERIFY(a0.await(MAGIC_DM_MESSAGE_SEND_RESPONSE, &refused));
        QCOMPARE(refused.payload.value("error").toString(), QStringLiteral("NOT_SUPPORTED"));

        ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "quarry"} });
    }

    void removingALinkTakesItsConversationsWithIt() {
        REQUIRE_ALL();

        const auto count = [&](const QString& sql) {
            const auto rows = server_.query(sql);
            return rows.isEmpty() ? -1 : rows.first().value(0).toInt();
        };
        QVERIFY(count(QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions s JOIN plexus_links l ON l.link_id = s.link_id "
                                     "WHERE l.alias = 'kestrel'")) > 0);

        QVERIFY(ask(*adminA_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", "kestrel"} }).status == 0);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE link_id NOT IN (SELECT link_id FROM plexus_links)")), 0);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM plexus_peer_heads WHERE link_id NOT IN (SELECT link_id FROM plexus_links)")), 0);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM dm_message_mailbox WHERE from_link_id IS NOT NULL "
                                      "AND from_link_id NOT IN (SELECT link_id FROM plexus_links)")), 0);

        // Sends still waiting for an answer there (the probes of a case before) are refused for their senders, held.
        QVERIFY(count(QStringLiteral("SELECT COUNT(*) FROM dm_control_mailbox WHERE kind = 'STATUS' AND payload LIKE '%NOT_LINKED%'")) >= 2);
        QCOMPARE(count(QStringLiteral("SELECT COUNT(*) FROM plexus_dm_sent WHERE link_id NOT IN (SELECT link_id FROM plexus_links)")), 0);

        QString why;
        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice_, 0, &why), qPrintable(why));
        QVERIFY(peerNamed(a0, QStringLiteral("kestrel")).isEmpty());
        QCOMPARE(lookup(a0, hexB_, bob_.user).payload.value("status").toString(), QStringLiteral("notLinked"));
    }
};

QTEST_MAIN(TestProtocolPlexusDm)
#include "tst_protocol_plexus_dm.moc"
