/**
 * @file tst_protocol_plexus_call.cpp
 * @brief DM calls across links (17g-4a, link feature "call/v1"): tickets, the live lane, the host's head rewrite, the relay.
 *
 * One part of the protocol tests, against the part's own server (A) with
 * FakeLiveKit, a relay configured (TURN_SECRET, TURN_URLS) and its allowlist
 * in a SQLite file of the test's own (TURN_DB). The other servers are peers
 * the test plays itself (support/PlexusFixture.h), so every live frame both
 * ways is seen exactly.
 *
 * What is checked: the login carries A's own calls and its media goes to a
 * linked server with call/v1; a linked server's media is cut to public
 * addresses, shown on the Plexus page and in the members' peers, and makes
 * the relay's allowlist rows; a peer without call/v1 gets no live frame and
 * is cut for sending one; a call hosted there gets its ticket from the host
 * over the lane, the relay's credentials (the HMAC of the header), a tunnel
 * for this device only, and its end; a call hosted here mints a fresh token
 * per connection and lets only GET /rtc and /rtc/validate reach LiveKit, with
 * Authorization, Host, the connection's headers and the device's details
 * replaced or gone, and nothing more of the client's before LiveKit switched
 * (a refusal and /rtc/validate close the connection); the gates
 * (conversation, the member's and the operator's blocks, a linked device,
 * caps, the host's rate limits) hold on both sides; a call id is one call's;
 * a device holds one relayed call, a member two, within a budget of tickets,
 * and a replaced call stays when the new one does not fit; a device flooding
 * its tunnel loses the connection; a link cut ends the calls on both sides;
 * the sweep ends a hosted call whose member stays away, takes out remote
 * participants no call holds, and ends a member's relayed call on a block;
 * and the other side's end ends a hosted call. A's own address never enters
 * the relay's allowlist. LiveKit's own room list is swept too (as after a
 * restart): remote participants in link rooms no call holds go, link or no
 * link. A new key approved for a link drops the old server's media, and the
 * relay's allowlist follows (17g-4b).
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include <QMessageAuthenticationCode>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::FakeLinkPeer;
using synapsys::test::FakeLiveKit;

namespace {
    using Account = DmSide::Account;

    /** @brief The relay A is given (SecureProtocol.h's test vector secret). */
    const char* const kTurnSecret = "synapsys-17g4-test-secret";
    const char* const kTurnUrls = "turn:127.0.0.1:3479?transport=udp,turn:127.0.0.1:3479?transport=tcp";

    /** @brief The features of a played server that takes part in calls, and of one that does not. */
    const QStringList kWithCalls{ QStringLiteral("link/v1"), QStringLiteral("dm/v1"), QStringLiteral("dm/v2"), QStringLiteral("call/v1") };
    const QStringList kWithoutCalls{ QStringLiteral("link/v1"), QStringLiteral("dm/v1"), QStringLiteral("dm/v2") };

    QString b64(const QByteArray& b) { return QString::fromLatin1(b.toBase64()); }
    QByteArray unb64(const QJsonValue& v) { return QByteArray::fromBase64(v.toString().toLatin1()); }

    QString randomHex(int bytes) {
        QByteArray out(bytes, '\0');
        randombytes_buf(out.data(), static_cast<size_t>(out.size()));
        return QString::fromLatin1(out.toHex());
    }

    /** @brief The tag a client names a server's people by (client LocalVault::serverTag()). */
    QString serverTag(const QByteArray& key) {
        const QByteArray input = QByteArray("synapsys-vault-server-v1", 25) + key;
        unsigned char out[16];
        crypto_generichash(out, sizeof(out), reinterpret_cast<const unsigned char*>(input.constData()), static_cast<unsigned long long>(input.size()),
                           nullptr, 0);
        return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
    }

    /** @brief A request head as the SDK sends it, with what must never reach the host's LiveKit. */
    QByteArray sdkHead(const QByteArray& path) {
        return "GET " + path + " HTTP/1.1\r\n"
               "Host: 127.0.0.1:41000\r\n"
               "Authorization: Bearer eyJhbGciOiJIUzI1NiJ9.e30.placeholder\r\n"
               "User-Agent: test-agent/1.0 (Linux)\r\n"
               "Connection: Upgrade\r\n"
               "Upgrade: websocket\r\n"
               "Sec-WebSocket-Version: 13\r\n"
               "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
               "\r\n";
    }
}

/**
 * @class TestProtocolPlexusCall
 * @brief A, with LiveKit and a relay, and played peers.
 */
class TestProtocolPlexusCall : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusCall() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("200"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        envOverrides_.insert(QStringLiteral("TURN_SECRET"), QLatin1String(kTurnSecret));
        envOverrides_.insert(QStringLiteral("TURN_URLS"), QLatin1String(kTurnUrls));
        envOverrides_.insert(QStringLiteral("TURN_DB"), turnDb());
        envOverrides_.insert(QStringLiteral("PLEXUS_MEDIA_ADDRESSES"), QStringLiteral("9.9.9.9,10.1.1.1"));
        envOverrides_.insert(QStringLiteral("PLEXUS_CALLS_PER_LINK"), QStringLiteral("2"));
        // 17g-7: announced media addresses are tied to the link's own connections by default; the played peer connects
        // from 127.0.0.1, so its announced ones count here as before (the tied default has the server's own tests).
        envOverrides_.insert(QStringLiteral("PLEXUS_MEDIA_ANY_ADDRESS"), QStringLiteral("1"));
    }

private:
    QTemporaryDir dir_;
    std::unique_ptr<ProtocolClient> admin_;
    std::unique_ptr<DmSide> side_;

    /** @brief A server the test plays: its peer, the numbers of its items, its alias and its name on the wire. */
    struct Played {
        FakeLinkPeer peer;
        quint64 seq = 1;
        QString alias;
        QString hex;
    };

#define REQUIRE_ALL()                                                                   \
    do {                                                                                \
        REQUIRE_SERVER();                                                               \
        if (!admin_ || !side_) QFAIL("no owner or DM side");                            \
    } while (false)

    static QString freshSeed() {
        if (sodium_init() < 0) return QString();
        QByteArray seed(32, '\0');
        randombytes_buf(seed.data(), seed.size());
        return QString::fromLatin1(seed.toBase64());
    }

    QString turnDb() const { return dir_.filePath(QStringLiteral("turndb")); }

    static QString describe(const QJsonObject& o) { return QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)); }
    static QString hexOf(const QString& formatted) { return QString(formatted).remove(QLatin1Char(':')).toLower(); }
    static QByteArray itemBody(const QJsonObject& o) { return QJsonDocument(o).toJson(QJsonDocument::Compact); }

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

    static bool waitLink(ProtocolClient& c, const QString& alias, const std::function<bool(const QJsonObject&)>& wanted, int timeoutMs = 15000) {
        QElapsedTimer clock;
        clock.start();
        QJsonObject link;
        do {
            link = linkNamed(page(c), alias);
            if (wanted(link)) return true;
            QThread::msleep(250);
        } while (clock.elapsed() < timeoutMs);
        qWarning().noquote() << "link" << alias << "last seen as" << describe(link);
        return false;
    }

    static QJsonObject peerNamed(ProtocolClient& c, const QString& alias) {
        for (const QJsonValue& v : ask(c, MAGIC_PLEXUS_PEERS_FETCH, MAGIC_PLEXUS_PEERS_FETCH_RESPONSE, {}).payload.value("servers").toArray())
            if (v.toObject().value("alias").toString() == alias) return v.toObject();
        return {};
    }

    static bool waitPeer(ProtocolClient& c, const QString& alias, const std::function<bool(const QJsonObject&)>& wanted, int timeoutMs = 15000) {
        QElapsedTimer clock;
        clock.start();
        QJsonObject shown;
        do {
            shown = peerNamed(c, alias);
            if (wanted(shown)) return true;
            QThread::msleep(250);
        } while (clock.elapsed() < timeoutMs);
        qWarning().noquote() << "peer" << alias << "last seen as" << describe(shown);
        return false;
    }

    /** @brief A frame of @p magic that @p wanted takes, within @p timeoutMs; the played peer is read meanwhile, so its link stays up. */
    static bool awaitWhere(ProtocolClient& c, quint32 magic, const std::function<bool(const QJsonObject&)>& wanted, Frame* out,
                           Played* played = nullptr, int timeoutMs = 12000) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < timeoutMs) {
            Frame f;
            if (c.await(magic, &f, 200) && wanted(f.payload)) {
                if (out) *out = f;
                return true;
            }
            if (played) played->peer.service(30);
        }
        return false;
    }

    /** @brief The live frame of @p op for @p callId (and @p conn, when given) the played peer gets next. */
    static bool awaitLive(Played& p, const QString& op, const QString& callId, QJsonObject* out, int conn = 0, int timeoutMs = 10000) {
        return p.peer.awaitLive([&](const QJsonObject& o) {
            return o.value("op").toString() == op && o.value("callId").toString() == callId && (conn == 0 || o.value("conn").toInt() == conn);
        }, out, timeoutMs);
    }

    /** @brief A played server linked with A as @p alias, its hello done, answering PINGs by itself. */
    bool linkPlayed(Played& p, const QString& alias, const QStringList& features) {
        QString why;
        p.alias = alias;
        p.hex = hexOf(p.peer.fingerprint());
        Frame f = ask(*admin_, MAGIC_PLEXUS_LINK_ADD, MAGIC_PLEXUS_LINK_ADD_RESPONSE,
                      { {"alias", alias}, {"address", "127.0.0.1:9"}, {"fingerprint", p.peer.fingerprint()} });
        if (f.status != 0) {
            qWarning().noquote() << "add" << alias << describe(f.payload);
            return false;
        }
        p.peer.setFeatures(features);
        p.peer.setAutoPong(true);
        if (!p.peer.open(server_.port(), &why) || !p.peer.hello(&why)) {
            qWarning().noquote() << "played peer" << alias << ":" << why;
            return false;
        }
        return waitLink(*admin_, alias, [](const QJsonObject& l) { return l.value("state").toString() == QLatin1String("up"); }, 10000);
    }

    void unlink(const QString& alias) {
        ask(*admin_, MAGIC_PLEXUS_LINK_REMOVE, MAGIC_PLEXUS_LINK_REMOVE_RESPONSE, { {"alias", alias} });
    }

    /** @brief One queued item from the played server, the first marked as a jump. */
    static void sendItem(Played& p, const QString& kind, const QByteArray& body) {
        const bool first = p.seq == 1;
        p.peer.sendItem(p.seq++, kind, body, first);
    }

    /** @brief The played server's media item. */
    static void announce(Played& p, bool host, bool relay, const QStringList& ips) {
        sendItem(p, QStringLiteral("call/media/v1"), itemBody({ {"host", host}, {"relay", relay}, {"ips", QJsonArray::fromStringList(ips)} }));
    }

    /** @brief alice asks the played server's person @p remoteUser; it accepts. */
    bool pairWith(Played& p, ProtocolClient& a0, const Account& alice, const QString& remoteUser) {
        const QString remoteDevice = randomHex(16);
        a0.send(MAGIC_DM_REQUEST, DmSide::remoteRequest(p.hex, remoteUser, remoteDevice, false));
        FakeLinkPeer::ReceivedItem req;
        if (!p.peer.awaitItem(QStringLiteral("dm/req/v1"), &req, 10000)) return false;
        sendItem(p, QStringLiteral("dm/accept/v1"),
                 itemBody({ {"id", b64(QByteArray::fromHex(randomHex(16).toLatin1()))}, {"fromUserId", remoteUser}, {"fromName", "playeduser"},
                            {"fromDeviceId", remoteDevice}, {"toUserId", alice.userId}, {"toDeviceId", a0.deviceId} }));
        return awaitWhere(a0, MAGIC_DM_REQUEST_ACCEPT, [&](const QJsonObject& o) {
            return o.value("fromServer").toString() == p.hex && o.value("fromUserId").toString() == remoteUser;
        }, nullptr, &p);
    }

    /** @brief A registered account, logged in and its device bound on @p c. */
    bool member(const QString& prefix, Account* a, ProtocolClient& c, int device = 0) {
        QString why;
        if (!side_->registerAccount(prefix, a)) return false;
        if (!side_->connect(c, *a, device, &why)) {
            qWarning().noquote() << "connect" << prefix << why;
            return false;
        }
        c.collect(300);
        return true;
    }

    /** @brief CALL_DM_TICKET for a person on the played server; the answer, or status 254 when it is to come later. */
    static Frame ticket(ProtocolClient& c, const Played& p, const QString& remote, const QString& callId, const QString& host,
                        bool waitAnswer = true) {
        c.forget();
        c.send(MAGIC_CALL_DM_TICKET, { {"peerId", remote}, {"toServer", p.hex}, {"callId", callId}, {"host", host} });
        Frame f;
        f.status = 254;
        if (waitAnswer && !c.await(MAGIC_CALL_DM_TICKET_RESPONSE, &f, 8000)) f.status = 255;
        return f;
    }

    /** @brief A call of @p c's member with @p remote, hosted on the played server: asked over the lane, answered, credentials at the device. */
    static bool callThere(Played& p, ProtocolClient& c, const QString& remote, const QString& callId) {
        ticket(c, p, remote, callId, QStringLiteral("there"), false);
        if (!awaitLive(p, QStringLiteral("ticket"), callId, nullptr)) return false;
        p.peer.sendLive({ {"callId", callId}, {"op", "ticketAnswer"}, {"ok", true} });
        Frame f;
        return awaitWhere(c, MAGIC_CALL_DM_TICKET_RESPONSE, [&](const QJsonObject& o) { return o.value("callId").toString() == callId; }, &f, &p)
            && f.status == 0;
    }

    /** @brief Whether @p c is told that tunnel connection @p conn of @p callId is closed, within @p timeoutMs. */
    static bool closedOnDevice(ProtocolClient& c, Played& p, const QString& callId, int conn, int timeoutMs = 5000) {
        return awaitWhere(c, MAGIC_PLEXUS_CALL_TUNNEL, [&](const QJsonObject& o) {
            return o.value("callId").toString() == callId && o.value("conn").toInt() == conn && o.value("op").toString() == QLatin1String("close");
        }, nullptr, &p, timeoutMs);
    }

    /** @brief What the host sends back on @p conn of @p callId until @p until is in it, or the connection closes. */
    static QByteArray dataUntil(Played& p, const QString& callId, int conn, const QByteArray& until, bool* closed, int timeoutMs = 8000) {
        QByteArray got;
        *closed = false;
        QElapsedTimer clock;
        clock.start();
        while (!got.contains(until) && clock.elapsed() < timeoutMs) {
            QJsonObject o;
            if (!p.peer.awaitLive([&](const QJsonObject& f) {
                    return f.value("callId").toString() == callId && f.value("conn").toInt() == conn
                        && (f.value("op").toString() == QLatin1String("data") || f.value("op").toString() == QLatin1String("close"));
                }, &o, 500))
                continue;
            if (o.value("op").toString() == QLatin1String("close")) {
                *closed = true;
                break;
            }
            got += unb64(o.value("data"));
        }
        return got;
    }

    /** @brief The played server asks A for its person's ticket; the answer it gets. */
    static QJsonObject hostTicket(Played& p, const QString& callId, const QString& remote, const QString& member, const QString& slot) {
        p.peer.sendLive({ {"callId", callId}, {"op", "ticket"}, {"fromUserId", remote}, {"toUserId", member}, {"slot", slot} });
        QJsonObject answer;
        if (!awaitLive(p, QStringLiteral("ticketAnswer"), callId, &answer)) return { {"error", "NO_ANSWER"} };
        return answer;
    }

    /** @brief The relay's allowlist rows in TURN_DB, sorted; within @p timeoutMs until they are @p wanted. */
    bool allowlistIs(const QStringList& wanted, int timeoutMs = 8000) {
        QElapsedTimer clock;
        clock.start();
        QStringList rows;
        do {
            rows.clear();
            {
                QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), QStringLiteral("turncheck"));
                db.setDatabaseName(turnDb());
                if (QFile::exists(turnDb()) && db.open()) {
                    QSqlQuery q(db);
                    if (q.exec(QStringLiteral("SELECT ip_range FROM allowed_peer_ip WHERE realm = ''")))
                        while (q.next()) rows << q.value(0).toString();
                    db.close();
                }
            }
            QSqlDatabase::removeDatabase(QStringLiteral("turncheck"));
            rows.sort();
            if (rows == wanted) return true;
            QThread::msleep(200);
        } while (clock.elapsed() < timeoutMs);
        qWarning().noquote() << "allowed_peer_ip:" << rows.join(QLatin1Char(','));
        return false;
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        Frame f;
        admin_ = std::make_unique<ProtocolClient>();
        if (!loginOwner(*admin_, &f) || f.status != 0) {
            admin_.reset();
            return;
        }
        admin_->collect(300);
        side_ = std::make_unique<DmSide>(server_.port(), [this](ProtocolClient& c) {
            Frame login;
            return loginOwner(c, &login) && login.status == 0;
        });
    }

    void cleanupTestCase() {
        admin_.reset();
        ProtocolCase::cleanupTestCase();
    }

    void ownFlagsMediaAndTheAllowlist() {
        REQUIRE_ALL();

        // The login says how A takes part: it hosts (LiveKit) and relays (TURN).
        Account alice;
        QVERIFY(side_->registerAccount(QStringLiteral("alice"), &alice));
        ProtocolClient a0;
        Frame login;
        QVERIFY(side_->login(a0, alice, &login));
        QCOMPARE(login.payload.value("calls").toObject(), (QJsonObject{ {"host", true}, {"relay", true} }));
        QString why;
        QVERIFY2(side_->bindDevice(a0, alice, 0, &why), qPrintable(why));
        a0.collect(300);

        // A's own media reaches a server with call/v1 when the link comes up: only its public address.
        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("osprey"), kWithCalls));
        FakeLinkPeer::ReceivedItem media;
        QVERIFY(p.peer.awaitItem(QStringLiteral("call/media/v1"), &media));
        QCOMPARE(QJsonDocument::fromJson(media.body).object(),
                 (QJsonObject{ {"host", true}, {"relay", true}, {"ips", QJsonArray{ "9.9.9.9" }} }));

        // Its media, cut to public unicast: on the Plexus page, in the members' peers, in the relay's allowlist.
        announce(p, true, true, { "10.0.0.1", "8.8.8.8", "fe80::1", "2a00:1450::1", "127.0.0.1", "203.0.113.9" });
        QVERIFY(waitLink(*admin_, QStringLiteral("osprey"), [](const QJsonObject& l) {
            return l.value("media").toObject() == QJsonObject{ {"host", true}, {"relay", true}, {"ips", QJsonArray{ "8.8.8.8", "2a00:1450::1" }} };
        }));
        QVERIFY(waitPeer(a0, QStringLiteral("osprey"), [](const QJsonObject& s) {
            return s.value("calls").toObject() == QJsonObject{ {"host", true}, {"relay", true} };
        }));
        QVERIFY(allowlistIs({ "2a00:1450::1", "8.8.8.8" }));

        // Not hosting any more: its addresses leave the allowlist; it still relays its members here.
        announce(p, false, true, { "8.8.8.8" });
        QVERIFY(allowlistIs({}));
        QVERIFY(waitPeer(a0, QStringLiteral("osprey"), [](const QJsonObject& s) {
            return s.value("calls").toObject() == QJsonObject{ {"host", false}, {"relay", true} };
        }));

        // Hosting again, then unlinked: gone again. A's own address (PLEXUS_MEDIA_ADDRESSES) never enters, whoever announces it.
        announce(p, true, true, { "8.8.8.8", "9.9.9.9" });
        QVERIFY(allowlistIs({ "8.8.8.8" }));
        unlink(QStringLiteral("osprey"));
        QVERIFY(allowlistIs({}));
    }

    void aPeerWithoutCallsGetsNoLiveFrame() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played q;
        QVERIFY(linkPlayed(q, QStringLiteral("aurora"), kWithoutCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("aurora")); });
        QVERIFY(pairWith(q, a0, alice, QStringLiteral("515151")));

        // Nothing either way: no ticket, no media, no live frame.
        const QString callId = randomHex(16);
        Frame f = ticket(a0, q, QStringLiteral("515151"), callId, QStringLiteral("there"));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_SUPPORTED"));
        f = ticket(a0, q, QStringLiteral("515151"), callId, QStringLiteral("here"));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_SUPPORTED"));
        QVERIFY(waitPeer(a0, QStringLiteral("aurora"), [](const QJsonObject& s) {
            return s.value("calls").toObject() == QJsonObject{ {"host", false}, {"relay", false} };
        }));
        QVERIFY(q.peer.takeLive(1000).isEmpty());
        for (const FakeLinkPeer::ReceivedItem& item : q.peer.takeItems(500)) QVERIFY(item.kind != QLatin1String("call/media/v1"));

        // One that sends a live frame anyway is cut, as for any frame it did not agree on.
        q.peer.sendLive({ {"callId", callId}, {"op", "ticket"}, {"fromUserId", "515151"}, {"toUserId", alice.userId}, {"slot", randomHex(16)} });
        QVERIFY(q.peer.awaitDisconnect(5000));
    }

    void aCallHostedThereGoesThroughTheTunnel() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0, a1;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));
        QString why;
        QVERIFY2(side_->connect(a1, alice, 1, &why), qPrintable(why));
        a1.collect(300);

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("falcon"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("falcon")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("616161");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("falcon"), [](const QJsonObject& s) { return s.value("calls").toObject().value("host").toBool(); }));

        // The ticket is asked of the host for alice, with a slot of this call's own.
        const QString callId = randomHex(16);
        ticket(a0, p, remote, callId, QStringLiteral("there"), false);
        QJsonObject asked;
        QVERIFY(awaitLive(p, QStringLiteral("ticket"), callId, &asked));
        QCOMPARE(asked.value("fromUserId").toString(), alice.userId);
        QCOMPARE(asked.value("toUserId").toString(), remote);
        QVERIFY(QRegularExpression(QStringLiteral("^[0-9a-f]{32}$")).match(asked.value("slot").toString()).hasMatch());
        p.peer.sendLive({ {"callId", callId}, {"op", "ticketAnswer"}, {"ok", true} });

        // Alice's device gets the relay's credentials: "<expiry>:<callId>" and its HMAC, for eight hours.
        Frame answer;
        QVERIFY(awaitWhere(a0, MAGIC_CALL_DM_TICKET_RESPONSE, [&](const QJsonObject& o) { return o.value("callId").toString() == callId; },
                           &answer, &p));
        QVERIFY2(answer.status == 0, qPrintable(describe(answer.payload)));
        QCOMPARE(answer.payload.value("tunnel").toBool(), true);
        QCOMPARE(answer.payload.value("toServer").toString(), p.hex);
        QVERIFY(!answer.payload.contains("token"));
        const QJsonObject relay = answer.payload.value("relay").toObject();
        QCOMPARE(relay.value("urls").toArray(), QJsonArray::fromStringList(QString::fromLatin1(kTurnUrls).split(QLatin1Char(','))));
        const QString username = relay.value("username").toString();
        QVERIFY(username.endsWith(QLatin1Char(':') + callId));
        const qint64 expiry = username.section(QLatin1Char(':'), 0, 0).toLongLong();
        QVERIFY(qAbs(expiry - (QDateTime::currentSecsSinceEpoch() + 8 * 3600)) < 120);
        QCOMPARE(relay.value("credential").toString(),
                 QString::fromLatin1(QMessageAuthenticationCode::hash(username.toUtf8(), kTurnSecret, QCryptographicHash::Sha1).toBase64()));

        // The tunnel: what the device opens goes over the lane as it was sent; what comes back reaches the device.
        const QByteArray head = "GET /route7/rtc?protocol=16 HTTP/1.1\r\nHost: 127.0.0.1:5\r\nUpgrade: websocket\r\n\r\n";
        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 1}, {"op", "open"}, {"data", b64(head)} });
        QJsonObject opened;
        QVERIFY(awaitLive(p, QStringLiteral("open"), callId, &opened, 1));
        QCOMPARE(unb64(opened.value("head")), head);

        p.peer.sendLive({ {"callId", callId}, {"op", "data"}, {"conn", 1}, {"data", b64("HTTP/1.1 101 Switching Protocols\r\n\r\n")} });
        Frame down;
        QVERIFY(awaitWhere(a0, MAGIC_PLEXUS_CALL_TUNNEL, [&](const QJsonObject& o) {
            return o.value("callId").toString() == callId && o.value("op").toString() == QLatin1String("data");
        }, &down, &p));
        QCOMPARE(down.payload.value("conn").toInt(), 1);
        QCOMPARE(unb64(down.payload.value("data")), QByteArray("HTTP/1.1 101 Switching Protocols\r\n\r\n"));

        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 1}, {"op", "data"}, {"data", b64("from-the-device")} });
        QJsonObject up;
        QVERIFY(awaitLive(p, QStringLiteral("data"), callId, &up, 1));
        QCOMPARE(unb64(up.value("data")), QByteArray("from-the-device"));

        // A connection never opened, a call nobody holds, alice's other device: closed there, nothing goes over the lane.
        const auto closedOn = [&](ProtocolClient& c, const QString& call, int conn) {
            return awaitWhere(c, MAGIC_PLEXUS_CALL_TUNNEL, [&](const QJsonObject& o) {
                return o.value("callId").toString() == call && o.value("conn").toInt() == conn && o.value("op").toString() == QLatin1String("close");
            }, nullptr, &p, 5000);
        };
        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 2}, {"op", "data"}, {"data", b64("stray")} });
        QVERIFY(closedOn(a0, callId, 2));
        const QString otherCall = randomHex(16);
        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", otherCall}, {"conn", 1}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(closedOn(a0, otherCall, 1));
        a1.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 3}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(closedOn(a1, callId, 3));
        for (const QJsonObject& o : p.peer.takeLive(600))
            QVERIFY2(o.value("conn").toInt() == 1 || o.value("callId").toString() != callId || o.value("op").toString() == QLatin1String("close"),
                     qPrintable(describe(o)));

        // The host closes a connection, then ends the call: the device is told both.
        p.peer.sendLive({ {"callId", callId}, {"op", "close"}, {"conn", 1} });
        QVERIFY(closedOn(a0, callId, 1));
        p.peer.sendLive({ {"callId", callId}, {"op", "end"}, {"reason", "host"} });
        Frame ended;
        QVERIFY(awaitWhere(a0, MAGIC_PLEXUS_CALL_ENDED, [&](const QJsonObject& o) { return o.value("callId").toString() == callId; }, &ended, &p));
        QCOMPARE(ended.payload, (QJsonObject{ {"server", p.hex}, {"callId", callId}, {"reason", "host"} }));
        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 1}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(closedOn(a0, callId, 1));

        // The host's refusals reach the device as they are, or as the one answer for all; no answer is unreachable.
        // (bob asks: a member's relay tickets are three at once.)
        Account bob;
        ProtocolClient b0;
        QVERIFY(member(QStringLiteral("bob"), &bob, b0));
        QVERIFY(pairWith(p, b0, bob, remote));
        const auto refused = [&](const QJsonValue& error, const QString& expected) {
            const QString id = randomHex(16);
            ticket(b0, p, remote, id, QStringLiteral("there"), false);
            if (!awaitLive(p, QStringLiteral("ticket"), id, nullptr)) return false;
            p.peer.sendLive({ {"callId", id}, {"op", "ticketAnswer"}, {"error", error} });
            Frame f;
            return awaitWhere(b0, MAGIC_CALL_DM_TICKET_RESPONSE, [&](const QJsonObject& o) { return o.value("callId").toString() == id; }, &f, &p)
                && f.status == 1 && f.payload.value("error").toString() == expected;
        };
        QVERIFY(refused(QStringLiteral("CALLS_FULL"), QStringLiteral("CALLS_FULL")));
        QVERIFY(refused(QStringLiteral("SOMETHING_ELSE"), QStringLiteral("CALL_UNAVAILABLE")));

        const QString silent = randomHex(16);
        ticket(b0, p, remote, silent, QStringLiteral("there"), false);
        QVERIFY(awaitLive(p, QStringLiteral("ticket"), silent, nullptr));
        Frame late;
        QVERIFY(awaitWhere(b0, MAGIC_CALL_DM_TICKET_RESPONSE, [&](const QJsonObject& o) { return o.value("callId").toString() == silent; },
                           &late, &p, 15000));
        QCOMPARE(late.payload.value("error").toString(), QStringLiteral("PEER_UNREACHABLE"));
    }

    void aCallHostedHereLetsOnlyTheSignalThrough() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("harrier"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("harrier")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("717171");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("harrier"), [](const QJsonObject& s) { return s.value("calls").toObject().value("relay").toBool(); }));

        // Alice's ticket: an ordinary one for the call's room, as her device.
        const QString callId = randomHex(16);
        Frame mine = ticket(a0, p, remote, callId, QStringLiteral("here"));
        QVERIFY2(mine.status == 0, qPrintable(describe(mine.payload)));
        QCOMPARE(mine.payload.value("url").toString(), liveKit_.url());
        const QJsonObject claims = FakeLiveKit::verified(mine.payload.value("token").toString());
        QCOMPARE(claims.value("sub").toString(), QStringLiteral("u%1.%2").arg(alice.userId, a0.deviceId));
        const QString room = claims.value("video").toObject().value("room").toString();
        QVERIFY2(QRegularExpression(QStringLiteral("^x[0-9]+_%1_%2$").arg(alice.userId, remote)).match(room).hasMatch(), qPrintable(room));

        // The played server asks for its person, then opens a signal connection with everything a device would say.
        const QString slot = randomHex(16);
        QCOMPARE(hostTicket(p, callId, remote, alice.userId, slot), (QJsonObject{ {"callId", callId}, {"op", "ticketAnswer"}, {"ok", true} }));
        liveKit_.forgetUpgrades();
        p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", 1},
                          {"head", b64(sdkHead("/rtc?access_token=x&auto_subscribe=0&sdk=cpp&version=1.12.2&protocol=16&os=linux"
                                               "&os_version=6.1&device_model=Laptop"))} });
        QJsonObject switched;
        QVERIFY(awaitLive(p, QStringLiteral("data"), callId, &switched, 1));
        QVERIFY(unb64(switched.value("data")).startsWith("HTTP/1.1 101"));

        // At LiveKit: /rtc with only what it needs, its own Host, and a token minted for the person and the slot.
        QVector<FakeLiveKit::Upgrade> seen = liveKit_.upgrades();
        QCOMPARE(seen.size(), 1);
        QCOMPARE(seen[0].path, QStringLiteral("/rtc?auto_subscribe=0&protocol=16"));
        QCOMPARE(seen[0].headers.value("host"), liveKit_.url().mid(5));
        QVERIFY(!seen[0].headers.contains("user-agent"));
        QVERIFY(!seen[0].raw.contains("placeholder"));
        QVERIFY(!seen[0].raw.contains("Laptop"));
        const QString authorization = seen[0].headers.value("authorization");
        QVERIFY(authorization.startsWith(QLatin1String("Bearer ")));
        const QJsonObject minted = FakeLiveKit::verified(authorization.mid(7));
        QCOMPARE(minted.value("sub").toString(), QStringLiteral("r%1-%2.%3").arg(serverTag(p.peer.publicKey()), remote, slot));
        QCOMPARE(minted.value("video").toObject().value("room").toString(), room);
        QCOMPARE(minted.value("video").toObject().value("canPublishData").toBool(true), false);
        const qint64 left = static_cast<qint64>(minted.value("exp").toDouble()) - QDateTime::currentSecsSinceEpoch();
        QVERIFY(left > 0 && left <= 61);

        // Both ways through: what the played server sends comes back from LiveKit's end.
        p.peer.sendLive({ {"callId", callId}, {"op", "data"}, {"conn", 1}, {"data", b64("through-the-host")} });
        QJsonObject echoed;
        QVERIFY(awaitLive(p, QStringLiteral("data"), callId, &echoed, 1));
        QCOMPARE(unb64(echoed.value("data")), QByteArray("through-the-host"));

        // /rtc/v1 and anything else: 404 from the host, nothing at LiveKit; /rtc/validate is let through the same way.
        const auto notFound = [&](const QByteArray& path, int conn) {
            p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", conn}, {"head", b64(sdkHead(path))} });
            QJsonObject answer;
            return awaitLive(p, QStringLiteral("data"), callId, &answer, conn) && unb64(answer.value("data")).startsWith("HTTP/1.1 404")
                && awaitLive(p, QStringLiteral("close"), callId, nullptr, conn);
        };
        QVERIFY(notFound("/rtc/v1?join_request=Cg8KBHRlc3Q", 2));
        QVERIFY(notFound("/twirp/livekit.RoomService/ListRooms", 3));
        QCOMPARE(liveKit_.upgrades().size(), 1);

        p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", 2}, {"head", b64(sdkHead("/rtc/validate?protocol=16&os=linux"))} });
        QJsonObject validated;
        QVERIFY(awaitLive(p, QStringLiteral("data"), callId, &validated, 2));
        QVERIFY(unb64(validated.value("data")).startsWith("HTTP/1.1 200"));
        seen = liveKit_.upgrades();
        QCOMPARE(seen.size(), 2);
        QCOMPARE(seen[1].path, QStringLiteral("/rtc/validate?protocol=16"));
        QCOMPARE(FakeLiveKit::verified(seen[1].headers.value("authorization").mid(7)).value("sub").toString(), minted.value("sub").toString());

        // A call by no other id here, and a person without a conversation, get nothing.
        const QString stranger = randomHex(16);
        p.peer.sendLive({ {"callId", stranger}, {"op", "open"}, {"conn", 1}, {"head", b64(sdkHead("/rtc"))} });
        QJsonObject strayAnswer;
        QVERIFY(awaitLive(p, QStringLiteral("data"), stranger, &strayAnswer, 1));
        QVERIFY(unb64(strayAnswer.value("data")).startsWith("HTTP/1.1 404"));
        QCOMPARE(hostTicket(p, randomHex(16), QStringLiteral("727272"), alice.userId, randomHex(16)).value("error").toString(),
                 QStringLiteral("CALL_UNAVAILABLE"));
        QCOMPARE(liveKit_.upgrades().size(), 2);
    }

    void theGatesHoldOnBothSides() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("kite"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("kite")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString r1 = QStringLiteral("818181"), r2 = QStringLiteral("828282"), r3 = QStringLiteral("838383");
        QVERIFY(pairWith(p, a0, alice, r1));
        QVERIFY(pairWith(p, a0, alice, r2));
        QVERIFY(pairWith(p, a0, alice, r3));
        QVERIFY(waitPeer(a0, QStringLiteral("kite"), [](const QJsonObject& s) {
            return s.value("calls").toObject() == QJsonObject{ {"host", true}, {"relay", true} };
        }));

        // Malformed, a server not linked, no conversation, a device not linked.
        Frame f = ask(a0, MAGIC_CALL_DM_TICKET, MAGIC_CALL_DM_TICKET_RESPONSE, { {"peerId", r1}, {"toServer", p.hex}, {"callId", randomHex(16)} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        f = ask(a0, MAGIC_CALL_DM_TICKET, MAGIC_CALL_DM_TICKET_RESPONSE,
                { {"peerId", r1}, {"toServer", p.hex}, {"callId", randomHex(16)}, {"host", "there"}, {"extra", 1} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        f = ask(a0, MAGIC_CALL_DM_TICKET, MAGIC_CALL_DM_TICKET_RESPONSE,
                { {"peerId", r1}, {"toServer", randomHex(32)}, {"callId", randomHex(16)}, {"host", "there"} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_LINKED"));
        QCOMPARE(ticket(a0, p, QStringLiteral("899999"), randomHex(16), QStringLiteral("there")).payload.value("error").toString(),
                 QStringLiteral("CALL_UNAVAILABLE"));
        ProtocolClient unbound;
        QVERIFY(side_->login(unbound, alice));
        QCOMPARE(ticket(unbound, p, r1, randomHex(16), QStringLiteral("there")).payload.value("error").toString(), QStringLiteral("DEVICE_NOT_LINKED"));

        // Alice's block of a person: no ticket either way, one answer for all.
        f = ask(a0, MAGIC_BLOCK_SET, MAGIC_BLOCK_SET_RESPONSE, { {"server", p.hex}, {"userId", r1}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(ticket(a0, p, r1, randomHex(16), QStringLiteral("there")).payload.value("error").toString(), QStringLiteral("CALL_UNAVAILABLE"));
        QCOMPARE(hostTicket(p, randomHex(16), r1, alice.userId, randomHex(16)).value("error").toString(), QStringLiteral("CALL_UNAVAILABLE"));
        f = ask(a0, MAGIC_BLOCK_SET, MAGIC_BLOCK_SET_RESPONSE, { {"server", p.hex}, {"userId", r1}, {"blocked", false} });
        QVERIFY(f.status == 0);

        // The operator's block of a person: the same (and their conversations end, so alice asks again after).
        f = ask(*admin_, MAGIC_PLEXUS_USER_BLOCK, MAGIC_PLEXUS_USER_BLOCK_RESPONSE, { {"fingerprint", p.hex}, {"userId", r2}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(hostTicket(p, randomHex(16), r2, alice.userId, randomHex(16)).value("error").toString(), QStringLiteral("CALL_UNAVAILABLE"));
        QCOMPARE(ticket(a0, p, r2, randomHex(16), QStringLiteral("here")).payload.value("error").toString(), QStringLiteral("CALL_UNAVAILABLE"));
        f = ask(*admin_, MAGIC_PLEXUS_USER_BLOCK, MAGIC_PLEXUS_USER_BLOCK_RESPONSE, { {"fingerprint", p.hex}, {"userId", r2}, {"blocked", false} });
        QVERIFY(f.status == 0);
        QVERIFY(pairWith(p, a0, alice, r2));

        // PLEXUS_CALLS_PER_LINK=2: two calls hosted for the link, the third is full, from either side.
        QCOMPARE(hostTicket(p, randomHex(16), r1, alice.userId, randomHex(16)).value("ok").toBool(), true);
        QCOMPARE(hostTicket(p, randomHex(16), r2, alice.userId, randomHex(16)).value("ok").toBool(), true);
        QCOMPARE(hostTicket(p, randomHex(16), r3, alice.userId, randomHex(16)).value("error").toString(), QStringLiteral("CALLS_FULL"));
        QCOMPARE(ticket(a0, p, r3, randomHex(16), QStringLiteral("here")).payload.value("error").toString(), QStringLiteral("CALLS_FULL"));

        // Ten tickets for one person in ten minutes; the eleventh is refused before anything is read.
        for (int i = 2; i <= 10; ++i)
            QVERIFY(hostTicket(p, randomHex(16), r3, alice.userId, randomHex(16)).value("error").toString() != QLatin1String("RATE_LIMITED"));
        QCOMPARE(hostTicket(p, randomHex(16), r3, alice.userId, randomHex(16)).value("error").toString(), QStringLiteral("RATE_LIMITED"));
    }

    void aLinkCutEndsTheCallsOnBothSides() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("merlin"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("merlin")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString there = QStringLiteral("919191"), here = QStringLiteral("929292");
        QVERIFY(pairWith(p, a0, alice, there));
        QVERIFY(pairWith(p, a0, alice, here));
        QVERIFY(waitPeer(a0, QStringLiteral("merlin"), [](const QJsonObject& s) {
            return s.value("calls").toObject() == QJsonObject{ {"host", true}, {"relay", true} };
        }));

        // A call of alice hosted there, and one hosted here for the played server's person.
        const QString callThere = randomHex(16);
        ticket(a0, p, there, callThere, QStringLiteral("there"), false);
        QVERIFY(awaitLive(p, QStringLiteral("ticket"), callThere, nullptr));
        p.peer.sendLive({ {"callId", callThere}, {"op", "ticketAnswer"}, {"ok", true} });
        Frame answer;
        QVERIFY(awaitWhere(a0, MAGIC_CALL_DM_TICKET_RESPONSE, [&](const QJsonObject& o) { return o.value("callId").toString() == callThere; },
                           &answer, &p));
        QCOMPARE(answer.status, quint8(0));

        const QString callHere = randomHex(16), slot = randomHex(16);
        QCOMPARE(hostTicket(p, callHere, here, alice.userId, slot).value("ok").toBool(), true);
        const QString identity = QStringLiteral("r%1-%2.%3").arg(serverTag(p.peer.publicKey()), here, slot);
        liveKit_.forget();

        // The link goes and stays away: alice's device is told, and the person there is taken out at LiveKit.
        p.peer.close();
        Frame ended;
        QVERIFY(awaitWhere(a0, MAGIC_PLEXUS_CALL_ENDED, [&](const QJsonObject& o) { return o.value("callId").toString() == callThere; }, &ended,
                           nullptr, 12000));
        QCOMPARE(ended.payload.value("reason").toString(), QStringLiteral("link"));
        QTRY_VERIFY_WITH_TIMEOUT(!liveKit_.callsOf(QStringLiteral("RemoveParticipant"), identity).isEmpty(), 10000);

        // Back up: the hosted call is gone, its connections refused.
        QString why;
        QVERIFY2(p.peer.open(server_.port(), &why) && p.peer.hello(&why), qPrintable(why));
        QVERIFY(waitLink(*admin_, QStringLiteral("merlin"), [](const QJsonObject& l) { return l.value("state").toString() == QLatin1String("up"); }));
        p.peer.sendLive({ {"callId", callHere}, {"op", "open"}, {"conn", 1}, {"head", b64(sdkHead("/rtc"))} });
        QJsonObject refused;
        QVERIFY(awaitLive(p, QStringLiteral("data"), callHere, &refused, 1));
        QVERIFY(unb64(refused.value("data")).startsWith("HTTP/1.1 404"));

        // Unlinked by the operator: at once.
        const QString callAgain = randomHex(16);
        ticket(a0, p, there, callAgain, QStringLiteral("there"), false);
        QVERIFY(awaitLive(p, QStringLiteral("ticket"), callAgain, nullptr));
        p.peer.sendLive({ {"callId", callAgain}, {"op", "ticketAnswer"}, {"ok", true} });
        QVERIFY(awaitWhere(a0, MAGIC_CALL_DM_TICKET_RESPONSE, [&](const QJsonObject& o) { return o.value("callId").toString() == callAgain; },
                           &answer, &p));
        unlink(QStringLiteral("merlin"));
        QVERIFY(awaitWhere(a0, MAGIC_PLEXUS_CALL_ENDED, [&](const QJsonObject& o) { return o.value("callId").toString() == callAgain; }, &ended,
                           nullptr, 5000));
        QCOMPARE(ended.payload.value("reason").toString(), QStringLiteral("link"));
    }

    void theSweepEndsAHostedCallWhoseMemberStaysAway() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("condor"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("condor")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("939393");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("condor"), [](const QJsonObject& s) { return s.value("calls").toObject().value("relay").toBool(); }));

        // Alice takes her ticket and never joins: the sweep (seconds under the test hooks) ends the call and tells the other side.
        const QString callId = randomHex(16), slot = randomHex(16);
        Frame mine = ticket(a0, p, remote, callId, QStringLiteral("here"));
        QVERIFY2(mine.status == 0, qPrintable(describe(mine.payload)));
        const QString room = FakeLiveKit::verified(mine.payload.value("token").toString()).value("video").toObject().value("room").toString();
        QCOMPARE(hostTicket(p, callId, remote, alice.userId, slot).value("ok").toBool(), true);
        const QString identity = QStringLiteral("r%1-%2.%3").arg(serverTag(p.peer.publicKey()), remote, slot);
        liveKit_.admit(room, identity);
        QJsonObject end;
        QVERIFY(awaitLive(p, QStringLiteral("end"), callId, &end, 0, 15000));
        QCOMPARE(end.value("reason").toString(), QStringLiteral("host"));
        QTRY_VERIFY_WITH_TIMEOUT(!liveKit_.isIn(room, identity), 5000);

        // In the room, she keeps it; once she leaves, it ends the same way.
        const QString again = randomHex(16);
        QVERIFY(ticket(a0, p, remote, again, QStringLiteral("here")).status == 0);
        const QString me = QStringLiteral("u%1.%2").arg(alice.userId, a0.deviceId);
        liveKit_.admit(room, me);
        QCOMPARE(hostTicket(p, again, remote, alice.userId, randomHex(16)).value("ok").toBool(), true);
        for (const QJsonObject& o : p.peer.takeLive(7000)) QVERIFY2(o.value("op").toString() != QLatin1String("end"), qPrintable(describe(o)));
        liveKit_.leave(room, me);
        QVERIFY(awaitLive(p, QStringLiteral("end"), again, nullptr, 0, 15000));
    }

    void theHostHoldsTheClientsBytesUntilLiveKitSwitched() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("shrike"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("shrike")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("747474");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("shrike"), [](const QJsonObject& s) { return s.value("calls").toObject().value("relay").toBool(); }));

        const QString callId = randomHex(16);
        QVERIFY(ticket(a0, p, remote, callId, QStringLiteral("here")).status == 0);
        QCOMPARE(hostTicket(p, callId, remote, alice.userId, randomHex(16)).value("ok").toBool(), true);
        liveKit_.forgetUpgrades();

        // A head that says what the connection and a body are, with more behind it.
        const auto headWith = [](const QByteArray& path) {
            return "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1:41000\r\nConnection: keep-alive, Upgrade\r\nUpgrade: websocket, h2c\r\n"
                   "Transfer-Encoding: chunked\r\nContent-Length: 5\r\nExpect: 100-continue\r\nSec-WebSocket-Version: 13\r\n"
                   "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
        };

        // /rtc: the host's own connection headers; what came behind the head reaches LiveKit only after its 101.
        p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", 1}, {"head", b64(headWith("/rtc?protocol=16") + "after-the-switch")} });
        bool closed = false;
        const QByteArray switched = dataUntil(p, callId, 1, "after-the-switch", &closed);
        QVERIFY2(switched.startsWith("HTTP/1.1 101") && !closed, switched.constData());
        QVector<FakeLiveKit::Upgrade> seen = liveKit_.upgrades();
        QCOMPARE(seen.size(), 1);
        QVERIFY2(seen[0].early.isEmpty(), seen[0].early.constData());
        QCOMPARE(seen[0].headers.value("connection"), QStringLiteral("Upgrade"));
        QCOMPARE(seen[0].headers.value("upgrade"), QStringLiteral("websocket"));
        QCOMPARE(seen[0].headers.value("sec-websocket-version"), QStringLiteral("13"));
        for (const char* gone : { "transfer-encoding", "content-length", "expect" }) QVERIFY2(!seen[0].headers.contains(gone), gone);

        // /rtc/validate: a plain GET that closes; nothing of the client's after its head, then the connection is closed.
        const QByteArray validateBehind = "GET /twirp/livekit.RoomService/SMUGGLED-VALIDATE HTTP/1.1\r\nHost: x\r\n\r\n";
        p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", 2}, {"head", b64(headWith("/rtc/validate?protocol=16") + validateBehind)} });
        p.peer.sendLive({ {"callId", callId}, {"op", "data"}, {"conn", 2}, {"data", b64("SMUGGLED-VALIDATE-DATA")} });
        const QByteArray validated = dataUntil(p, callId, 2, "\r\n\r\nok", &closed);
        QVERIFY2(validated.startsWith("HTTP/1.1 200"), validated.constData());
        QVERIFY(closed || awaitLive(p, QStringLiteral("close"), callId, nullptr, 2));
        seen = liveKit_.upgrades();
        QCOMPARE(seen.size(), 2);
        QCOMPARE(seen[1].headers.value("connection"), QStringLiteral("close"));
        for (const char* gone : { "upgrade", "sec-websocket-key", "sec-websocket-version", "transfer-encoding", "content-length" })
            QVERIFY2(!seen[1].headers.contains(gone), gone);

        // An /rtc LiveKit refuses: its answer goes back, then the connection closes; what was held never reaches LiveKit.
        const QByteArray denyBehind = "GET /twirp/livekit.RoomService/SMUGGLED-DENY HTTP/1.1\r\nHost: x\r\n\r\n";
        p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", 3}, {"head", b64(headWith("/rtc?protocol=16&deny=1") + denyBehind)} });
        p.peer.sendLive({ {"callId", callId}, {"op", "data"}, {"conn", 3}, {"data", b64("SMUGGLED-DENY-DATA")} });
        const QByteArray denied = dataUntil(p, callId, 3, "denied", &closed);
        QVERIFY2(denied.startsWith("HTTP/1.1 401"), denied.constData());
        QVERIFY(closed || awaitLive(p, QStringLiteral("close"), callId, nullptr, 3));

        p.peer.service(800);
        const QByteArray atLiveKit = liveKit_.received();
        QVERIFY(atLiveKit.contains("after-the-switch"));
        for (const char* never : { "SMUGGLED-VALIDATE", "SMUGGLED-DENY", "twirp/livekit.RoomService/SMUGGLED" }) QVERIFY2(!atLiveKit.contains(never), never);
        QCOMPARE(liveKit_.upgrades().size(), 3);
    }

    void aCallIdBelongsToOneCall() {
        REQUIRE_ALL();
        Account dave;
        ProtocolClient d0;
        QVERIFY(member(QStringLiteral("dave"), &dave, d0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("eider"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("eider")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString r1 = QStringLiteral("787878"), r2 = QStringLiteral("797979");
        QVERIFY(pairWith(p, d0, dave, r1));
        QVERIFY(pairWith(p, d0, dave, r2));
        QVERIFY(waitPeer(d0, QStringLiteral("eider"), [](const QJsonObject& s) {
            return s.value("calls").toObject() == QJsonObject{ {"host", true}, {"relay", true} };
        }));

        // Hosted there: the same id for another person is refused.
        const QString there = randomHex(16);
        QVERIFY(callThere(p, d0, r1, there));
        QCOMPARE(ticket(d0, p, r2, there, QStringLiteral("there")).payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));

        // Hosted here: the same, from either side.
        const QString here = randomHex(16);
        QVERIFY(ticket(d0, p, r1, here, QStringLiteral("here")).status == 0);
        QCOMPARE(ticket(d0, p, r2, here, QStringLiteral("here")).payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        QCOMPARE(hostTicket(p, here, r2, dave.userId, randomHex(16)).value("error").toString(), QStringLiteral("CALL_UNAVAILABLE"));
        QCOMPARE(hostTicket(p, here, r1, dave.userId, randomHex(16)).value("ok").toBool(), true);
    }

    void relayedCallsAreBoundedPerDeviceAndMember() {
        REQUIRE_ALL();
        Account carol, erin, gina;
        ProtocolClient c0, e0, e1, e2, g0;
        QVERIFY(member(QStringLiteral("carol"), &carol, c0));
        QVERIFY(member(QStringLiteral("erin"), &erin, e0));
        QVERIFY(member(QStringLiteral("gina"), &gina, g0));
        QString why;
        QVERIFY2(side_->connect(e1, erin, 1, &why), qPrintable(why));
        QVERIFY2(side_->connect(e2, erin, 2, &why), qPrintable(why));

        Played p, q;
        QVERIFY(linkPlayed(p, QStringLiteral("puffin"), kWithCalls));
        const auto unlinkedP = qScopeGuard([this] { unlink(QStringLiteral("puffin")); });
        QVERIFY(linkPlayed(q, QStringLiteral("gannet"), kWithCalls));
        const auto unlinkedQ = qScopeGuard([this] { unlink(QStringLiteral("gannet")); });
        announce(p, true, true, { "8.8.4.4" });
        announce(q, true, true, { "8.8.4.4" });
        const QString rp1 = QStringLiteral("811811"), rp3 = QStringLiteral("813813"), rq1 = QStringLiteral("821821"),
                      rq2 = QStringLiteral("822822"), rq3 = QStringLiteral("823823"), rg = QStringLiteral("831831");
        QVERIFY(pairWith(p, c0, carol, rp1));
        QVERIFY(pairWith(q, c0, carol, rq3));
        QVERIFY(pairWith(q, e0, erin, rq1));
        QVERIFY(pairWith(q, e0, erin, rq2));
        QVERIFY(pairWith(p, e0, erin, rp3));
        QVERIFY(pairWith(p, g0, gina, rg));
        q.peer.service(30);
        QVERIFY(waitPeer(c0, QStringLiteral("puffin"), [](const QJsonObject& s) { return s.value("calls").toObject().value("host").toBool(); }));
        QVERIFY(waitPeer(c0, QStringLiteral("gannet"), [](const QJsonObject& s) { return s.value("calls").toObject().value("host").toBool(); }));

        // carol holds a call hosted on puffin; erin fills gannet (two per link here) with two calls of two devices.
        const QString held = randomHex(16);
        QVERIFY(callThere(p, c0, rp1, held));
        QVERIFY(callThere(q, e0, rq1, randomHex(16)));
        QVERIFY(callThere(q, e1, rq2, randomHex(16)));
        p.peer.service(30);

        // A member holds two at once: erin's third device gets none, on a link with room.
        QCOMPARE(ticket(e2, p, rp3, randomHex(16), QStringLiteral("there")).payload.value("error").toString(), QStringLiteral("CALLS_FULL"));

        // carol's device asks for another on the full link: refused, and the call it holds stays.
        c0.forget();
        QCOMPARE(ticket(c0, q, rq3, randomHex(16), QStringLiteral("there")).payload.value("error").toString(), QStringLiteral("CALLS_FULL"));
        const QByteArray head = "GET /route7/rtc?protocol=16 HTTP/1.1\r\nHost: 127.0.0.1:5\r\n\r\n";
        c0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", held}, {"conn", 1}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(awaitLive(p, QStringLiteral("open"), held, nullptr, 1));
        Frame f;
        QVERIFY(!c0.await(MAGIC_PLEXUS_CALL_ENDED, &f, 300));
        q.peer.service(30);

        // One call per device: gina's next call ends the one before, on her device and at the host.
        const QString first = randomHex(16), second = randomHex(16), third = randomHex(16);
        QVERIFY(callThere(p, g0, rg, first));
        QVERIFY(callThere(p, g0, rg, second));
        QJsonObject end;
        QVERIFY(awaitLive(p, QStringLiteral("end"), first, &end));
        QCOMPARE(end.value("reason").toString(), QStringLiteral("host"));
        QVERIFY(awaitWhere(g0, MAGIC_PLEXUS_CALL_ENDED, [&](const QJsonObject& o) { return o.value("callId").toString() == first; }, nullptr, &p));
        g0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", first}, {"conn", 1}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(closedOnDevice(g0, p, first, 1));

        // Three relay tickets at once, then six an hour: the fourth is refused before anything is asked.
        QVERIFY(callThere(p, g0, rg, third));
        QCOMPARE(ticket(g0, p, rg, randomHex(16), QStringLiteral("there")).payload.value("error").toString(), QStringLiteral("RATE_LIMITED"));
    }

    void strayRemoteParticipantsAndTheOtherSidesEnd() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("skua"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("skua")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("757575");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("skua"), [](const QJsonObject& s) { return s.value("calls").toObject().value("relay").toBool(); }));

        const QString callId = randomHex(16), slot = randomHex(16);
        Frame mine = ticket(a0, p, remote, callId, QStringLiteral("here"));
        QVERIFY2(mine.status == 0, qPrintable(describe(mine.payload)));
        const QString room = FakeLiveKit::verified(mine.payload.value("token").toString()).value("video").toObject().value("room").toString();
        QCOMPARE(hostTicket(p, callId, remote, alice.userId, slot).value("ok").toBool(), true);
        const QString tag = serverTag(p.peer.publicKey());
        const QString identity = QStringLiteral("r%1-%2.%3").arg(tag, remote, slot);
        const QString me = QStringLiteral("u%1.%2").arg(alice.userId, a0.deviceId);

        // A remote participant no call holds (a token refreshed through the tunnel, an old slot) goes at the next sweep.
        const QString stray = QStringLiteral("r%1-%2.%3").arg(tag, remote, randomHex(16));
        liveKit_.admit(room, me);
        liveKit_.admit(room, identity);
        liveKit_.admit(room, stray);
        QTRY_VERIFY_WITH_TIMEOUT(!liveKit_.isIn(room, stray), 6000);
        QVERIFY(liveKit_.isIn(room, identity));
        QVERIFY(liveKit_.isIn(room, me));

        // The other side ends the call: its person goes, nothing is said back, its connections are refused.
        p.peer.sendLive({ {"callId", callId}, {"op", "end"}, {"reason", "host"} });
        QTRY_VERIFY_WITH_TIMEOUT(!liveKit_.isIn(room, identity), 6000);
        for (const QJsonObject& o : p.peer.takeLive(1500)) QVERIFY2(o.value("op").toString() != QLatin1String("end"), qPrintable(describe(o)));
        p.peer.sendLive({ {"callId", callId}, {"op", "open"}, {"conn", 1}, {"head", b64(sdkHead("/rtc"))} });
        QJsonObject refused;
        QVERIFY(awaitLive(p, QStringLiteral("data"), callId, &refused, 1));
        QVERIFY(unb64(refused.value("data")).startsWith("HTTP/1.1 404"));

        // Back in the ended call's room with such a token: taken out again.
        liveKit_.admit(room, identity);
        QTRY_VERIFY_WITH_TIMEOUT(!liveKit_.isIn(room, identity), 6000);
        liveKit_.leave(room, me);
    }

    void theHomeSideEndsACallOnABlock() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("auk"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("auk")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("767676");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("auk"), [](const QJsonObject& s) { return s.value("calls").toObject().value("host").toBool(); }));

        const QString callId = randomHex(16);
        QVERIFY(callThere(p, a0, remote, callId));

        // Alice blocks the person: the sweep ends her side, tells the host, and the tunnel is gone.
        Frame f = ask(a0, MAGIC_BLOCK_SET, MAGIC_BLOCK_SET_RESPONSE, { {"server", p.hex}, {"userId", remote}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        Frame ended;
        QVERIFY(awaitWhere(a0, MAGIC_PLEXUS_CALL_ENDED, [&](const QJsonObject& o) { return o.value("callId").toString() == callId; }, &ended, &p));
        QCOMPARE(ended.payload.value("reason").toString(), QStringLiteral("blocked"));
        QJsonObject end;
        QVERIFY(awaitLive(p, QStringLiteral("end"), callId, &end));
        QCOMPARE(end.value("reason").toString(), QStringLiteral("blocked"));
        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 1}, {"op", "open"}, {"data", b64(sdkHead("/rtc"))} });
        QVERIFY(closedOnDevice(a0, p, callId, 1));
        ask(a0, MAGIC_BLOCK_SET, MAGIC_BLOCK_SET_RESPONSE, { {"server", p.hex}, {"userId", remote}, {"blocked", false} });
    }

    void aDeviceFloodingItsTunnelLosesTheConnection() {
        REQUIRE_ALL();
        Account alice;
        ProtocolClient a0;
        QVERIFY(member(QStringLiteral("alice"), &alice, a0));

        Played p;
        QVERIFY(linkPlayed(p, QStringLiteral("gull"), kWithCalls));
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("gull")); });
        announce(p, true, true, { "8.8.4.4" });
        const QString remote = QStringLiteral("777777");
        QVERIFY(pairWith(p, a0, alice, remote));
        QVERIFY(waitPeer(a0, QStringLiteral("gull"), [](const QJsonObject& s) { return s.value("calls").toObject().value("host").toBool(); }));

        const QString callId = randomHex(16);
        QVERIFY(callThere(p, a0, remote, callId));
        const QByteArray head = sdkHead("/rtc");
        a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 1}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(awaitLive(p, QStringLiteral("open"), callId, nullptr, 1));

        // 600 frames at once: about the device's burst goes over the lane, then the connection is closed both ways.
        for (int i = 0; i < 600; ++i) a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 1}, {"op", "data"}, {"data", b64("x")} });
        QVERIFY(closedOnDevice(a0, p, callId, 1, 8000));
        QVERIFY(awaitLive(p, QStringLiteral("close"), callId, nullptr, 1));
        int through = 0;
        for (const QJsonObject& o : p.peer.takeLive(1500))
            if (o.value("op").toString() == QLatin1String("data") && o.value("conn").toInt() == 1) ++through;
        QVERIFY2(through > 0 && through < 450, qPrintable(QString::number(through)));

        // Opens have their own budget, eight in ten seconds: of twelve, the last few never reach the host.
        a0.forget();
        for (int i = 0; i < 12; ++i) a0.send(MAGIC_PLEXUS_CALL_TUNNEL, { {"callId", callId}, {"conn", 2}, {"op", "open"}, {"data", b64(head)} });
        QVERIFY(closedOnDevice(a0, p, callId, 2, 8000));
        int opens = 0;
        for (const QJsonObject& o : p.peer.takeLive(1500))
            if (o.value("op").toString() == QLatin1String("open") && o.value("conn").toInt() == 2) ++opens;
        QVERIFY2(opens >= 7 && opens <= 9, qPrintable(QString::number(opens)));
    }

    void liveKitsRoomListIsSweptForStrays() {
        REQUIRE_ALL();

        // What a restart leaves at LiveKit: remote participants in link rooms no call holds (links A never had among them).
        const QString tag = randomHex(16);
        const QString gone = QStringLiteral("x987654_1_2");
        const QString otherGone = QStringLiteral("x1_2_3");
        const QString stray = QStringLiteral("r%1-5.%2").arg(tag, randomHex(16));
        const QString otherStray = QStringLiteral("r%1-6.%2").arg(tag, randomHex(16));
        const QString member = QStringLiteral("u1.%1").arg(randomHex(16));
        const QString channel = QStringLiteral("c424242");
        const QString notALinkRoom = QStringLiteral("x0424242_1_2");
        const QString lookalike = QStringLiteral("r%1-7.%2").arg(tag, randomHex(16));
        const auto cleaned = qScopeGuard([&] {
            liveKit_.leave(gone, member);
            liveKit_.leave(channel, lookalike);
            liveKit_.leave(notALinkRoom, lookalike);
        });
        liveKit_.admit(gone, stray);
        liveKit_.admit(gone, member);
        liveKit_.admit(otherGone, otherStray);
        liveKit_.admit(channel, lookalike);
        liveKit_.admit(notALinkRoom, lookalike);

        // Within a pass (two seconds under the test hooks): the remote ones go; members and other rooms stay untouched.
        QTRY_VERIFY_WITH_TIMEOUT(!liveKit_.isIn(gone, stray) && !liveKit_.isIn(otherGone, otherStray), 8000);
        QVERIFY(liveKit_.isIn(gone, member));
        QVERIFY(liveKit_.isIn(channel, lookalike));
        QVERIFY(liveKit_.isIn(notALinkRoom, lookalike));

        // Listed with a token that may list rooms; only link rooms asked about, each with its own admin token.
        bool listed = false;
        for (const FakeLiveKit::Call& c : liveKit_.calls()) {
            if (c.method == QLatin1String("ListRooms")) listed = listed || c.authorized;
            if (c.method == QLatin1String("ListParticipants") && (c.room == channel || c.room == notALinkRoom))
                QFAIL(qPrintable("a room that is no link's was asked about: " + c.room));
        }
        QVERIFY(listed);
        QVERIFY(!liveKit_.callsOf(QStringLiteral("RemoveParticipant"), stray).isEmpty());
        QVERIFY(liveKit_.callsOf(QStringLiteral("RemoveParticipant"), member).isEmpty());
        QVERIFY(liveKit_.callsOf(QStringLiteral("RemoveParticipant"), lookalike).isEmpty());
    }

    void aNewKeyDropsTheOldServersMedia() {
        REQUIRE_ALL();
        QString why;

        // B, a second server: A dials B's address for the played server and meets B's key there.
        ExtraServer b;
        QVERIFY2(b.start({}, &why), qPrintable(why));
        ProtocolClient probe;
        QVERIFY2(probe.open(b.port(), &why), qPrintable(why));
        const QString fpB = synapsys::network::identityFingerprint(probe.serverIdentityKey());
        probe.close();

        Played p;
        p.alias = QStringLiteral("petrel");
        p.hex = hexOf(p.peer.fingerprint());
        const auto unlinked = qScopeGuard([this] { unlink(QStringLiteral("petrel")); });
        Frame f = ask(*admin_, MAGIC_PLEXUS_LINK_ADD, MAGIC_PLEXUS_LINK_ADD_RESPONSE,
                      { {"alias", p.alias}, {"address", QStringLiteral("127.0.0.1:%1").arg(b.port())}, {"fingerprint", p.peer.fingerprint()} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(waitLink(*admin_, p.alias, [&](const QJsonObject& l) {
            return l.value("state").toString() == QLatin1String("keyChanged") && hexOf(l.value("pendingFingerprint").toString()) == hexOf(fpB);
        }, 20000));

        // The pinned key comes in by itself and announces its media: the link carries it, the relay may send there.
        p.peer.setFeatures(kWithCalls);
        p.peer.setAutoPong(true);
        QVERIFY2(p.peer.open(server_.port(), &why) && p.peer.hello(&why), qPrintable(why));
        QVERIFY(waitLink(*admin_, p.alias, [](const QJsonObject& l) { return l.value("state").toString() == QLatin1String("up"); }, 10000));
        announce(p, true, true, { "8.8.4.4" });
        QVERIFY(waitLink(*admin_, p.alias, [](const QJsonObject& l) {
            return l.value("media").toObject().value("ips").toArray() == QJsonArray{ "8.8.4.4" };
        }));
        QVERIFY(allowlistIs({ "8.8.4.4" }));

        // B's key approved: another server now, so what the old one said of its media is gone, and the allowlist with it.
        f = ask(*admin_, MAGIC_PLEXUS_LINK_APPROVE, MAGIC_PLEXUS_LINK_APPROVE_RESPONSE, { {"alias", p.alias}, {"fingerprint", fpB} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(p.peer.awaitDisconnect(5000));
        QVERIFY(allowlistIs({}));
        QVERIFY(waitLink(*admin_, p.alias, [&](const QJsonObject& l) {
            return hexOf(l.value("fingerprint").toString()) == hexOf(fpB)
                && l.value("media").toObject() == QJsonObject{ {"host", false}, {"relay", false}, {"ips", QJsonArray{}} };
        }));
    }
};

QTEST_MAIN(TestProtocolPlexusCall)
#include "tst_protocol_plexus_call.moc"
