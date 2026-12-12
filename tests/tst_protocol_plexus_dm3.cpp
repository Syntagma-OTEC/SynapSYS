/**
 * @file tst_protocol_plexus_dm3.cpp
 * @brief Files, profiles, blocks and forgetting across links between real servers (17g-3a, link feature "dm/v2").
 *
 * One part of the protocol tests, against two servers of its own: A (the
 * part's server) and B, both with PLEXUS_TEST_HOOKS=1, B with Apoptosis
 * Codes armed. A and B are linked ("kestrel" on A, "syntagma" on B). Peers
 * the test plays itself (support/PlexusFixture.h) stand in for a server that
 * names a file it never pushed, pushes a chunk twice, sends a hostile
 * profile, forgets one of its people twice, or has only dm/v1.
 *
 * What is checked: members see the file limit and the linked server's own
 * name; a file goes before its message, arrives byte for byte under the
 * derived id for the recipient's devices, is kept for the sender's other
 * device, and is let go; uploads are refused where they could not go; a
 * message naming a file not pushed whole is refused, and duplicates of a
 * chunk are harmless; profiles reach only members who talk with the person,
 * cleaned and rebuilt, and avatars only to them; a member's block drops what
 * the person sends without a word and answers lookups as for nobody; an
 * operator's block ends every conversation with by: server; deleting an
 * account and erasing it with an Apoptosis code are told alike, and the
 * erase leaves no Plexus rows of the account; a ban drops queued items only;
 * a forget is taken once and only for its own link; a peer without dm/v2
 * gets none of it; chunks pushed without their message are capped as whole
 * files are; a blocked sender gets the very answers an unblocked one gets;
 * and (with SYNAPSYS_SERVER_BIN_PREVIOUS set to a server of the migration
 * before) a database that server left with data comes up intact.
 */

#include "support/ProtocolCase.h"
#include "support/PlexusFixture.h"
#include "support/PlexusDmSide.h"

#include <QScopeGuard>
#include <QTemporaryDir>

using synapsys::test::DmSide;
using synapsys::test::ExtraServer;
using synapsys::test::ownFingerprint;
using synapsys::test::FakeLinkPeer;
using synapsys::test::freshSeed;
using synapsys::test::ask;

namespace {
    using Account = DmSide::Account;

    /** @brief A valid 1x1 PNG, as a client uploads an avatar. */
    const char* const kTinyPng = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";

    /** @brief Bytes of one stored chunk and of one pushed chunk (server AttachmentHandler.h, PlexusPeopleRules.h). */
    constexpr int kChunk = 256 * 1024;
    constexpr int kLinkChunk = 2 * 1024 * 1024;
}

/**
 * @class TestProtocolPlexusDm3
 * @brief Two servers, A–B linked, and played peers.
 */
class TestProtocolPlexusDm3 : public ProtocolCase {
    Q_OBJECT

public:
    TestProtocolPlexusDm3() : ProtocolCase(Setup::Owner) {
        envOverrides_.insert(QStringLiteral("PLEXUS_TEST_HOOKS"), QStringLiteral("1"));
        envOverrides_.insert(QStringLiteral("QUERY_RATE_LIMIT"), QStringLiteral("100000"));
        envOverrides_.insert(QStringLiteral("CHAT_RATE_LIMIT"), QStringLiteral("200"));
        envOverrides_.insert(QStringLiteral("SERVER_IDENTITY_SEED_B64"), freshSeed());
        // Small enough that two pushed chunks overflow it (the cap case); one 2 MB file still fits.
        envOverrides_.insert(QStringLiteral("PLEXUS_FILES_MAX_MB"), QStringLiteral("3"));
    }

private:
    ExtraServer b_;
    bool extrasUp_ = false;
    QString extrasWhy_;

    std::unique_ptr<ProtocolClient> adminA_, adminB_;
    QString hexA_, hexB_;

    std::unique_ptr<DmSide> sideA_, sideB_;
    QJsonObject deletedEnd_;    ///< The ending a deletion was told with, to compare the Apoptosis one with.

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

    static QByteArray random(int n) {
        QByteArray out(n, '\0');
        randombytes_buf(out.data(), static_cast<size_t>(n));
        return out;
    }

    static QJsonObject page(ProtocolClient& c) {
        c.forget();
        return ask(c, Magic::PlexusLinksFetch, Magic::PlexusLinksFetchResponse, {}).payload;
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
        return ask(c, Magic::PlexusLinkAdd, Magic::PlexusLinkAddResponse, { {"alias", alias}, {"address", address}, {"fingerprint", fingerprint} });
    }

    static bool awaitWhere(ProtocolClient& c, Magic magic, const std::function<bool(const QJsonObject&)>& wanted, Frame* out,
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

    static int countWhere(ProtocolClient& c, Magic magic, const std::function<bool(const QJsonObject&)>& wanted, int quietMs) {
        int n = 0;
        for (const Frame& f : c.collect(quietMs))
            if (f.magic == magic && wanted(f.payload)) ++n;
        return n;
    }

    static QJsonObject peerNamed(ProtocolClient& c, const QString& alias) {
        for (const QJsonValue& v : ask(c, Magic::PlexusPeersFetch, Magic::PlexusPeersFetchResponse, {}).payload.value("servers").toArray())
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

    static Frame lookup(ProtocolClient& c, const QString& server, const QString& name) {
        return ask(c, Magic::PlexusDmLookup, Magic::PlexusDmLookupResponse, { {"server", server}, {"name", name}, {"knownSize", 0} });
    }

    /** @brief The id a pushed file is parked under (server PlexusPeopleRules.h, the shared vector). */
    static QString parkedId(const QString& senderServerHex, const QString& attachmentId) {
        const QByteArray input = QByteArrayLiteral("SynapSYS/plexus/file/v1") + QByteArray::fromHex(senderServerHex.toLatin1())
                               + QByteArray::fromHex(attachmentId.toLatin1());
        unsigned char out[16];
        crypto_generichash(out, sizeof(out), reinterpret_cast<const unsigned char*>(input.constData()), static_cast<unsigned long long>(input.size()),
                           nullptr, 0);
        return QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex());
    }

    /** @brief Uploads @p blob as @p begin says; the attachment id, or empty with @p error set. */
    static QString upload(ProtocolClient& c, QJsonObject begin, const QByteArray& blob, QString* error = nullptr) {
        begin.insert("ref", QStringLiteral("r1"));
        begin.insert("size", static_cast<qint64>(blob.size()));
        c.forget();
        const Frame started = ask(c, Magic::AttachBegin, Magic::AttachBeginResponse, begin);
        if (started.status != 0) {
            if (error) *error = started.payload.value("error").toString();
            return {};
        }
        const QString id = started.payload.value("attachmentId").toString();
        for (int i = 0; i * kChunk < blob.size(); ++i) {
            const Frame f = ask(c, Magic::AttachChunk, Magic::AttachChunkResponse,
                                { {"attachmentId", id}, {"index", i}, {"data", b64(blob.mid(i * kChunk, kChunk))} });
            if (f.status != 0) {
                if (error) *error = f.payload.value("error").toString();
                return {};
            }
        }
        return id;
    }

    /** @brief Fetches every chunk of @p id; empty with @p error set when any is refused. */
    static QByteArray fetch(ProtocolClient& c, const QString& id, QString* error = nullptr) {
        QByteArray out;
        int count = 1;
        for (int i = 0; i < count; ++i) {
            c.forget();
            const Frame f = ask(c, Magic::AttachFetch, Magic::AttachFetchResponse, { {"attachmentId", id}, {"index", i} });
            if (f.status != 0) {
                if (error) *error = f.payload.value("error").toString();
                return {};
            }
            count = f.payload.value("chunkCount").toInt();
            out.append(QByteArray::fromBase64(f.payload.value("data").toString().toLatin1()));
        }
        return out;
    }

    /** @brief alice (on @p a) asks bob (on @p b) and bob accepts; true once alice heard it. */
    bool establish(ProtocolClient& a, const Account& alice, ProtocolClient& b, const Account& bob, const QString& aliceServer,
                   const QString& bobServer) {
        a.send(Magic::DmRequest, DmSide::remoteRequest(bobServer, bob.userId, b.deviceId, false));
        Frame f;
        if (!awaitWhere(b, Magic::DmRequest, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice.userId; }, &f)) {
            qWarning() << "establish: no request reached the other side";
            return false;
        }
        b.send(Magic::DmRequestAccept, { {"toServer", aliceServer}, {"toUserId", alice.userId}, {"toDeviceId", a.deviceId} });
        if (!awaitWhere(a, Magic::DmRequestAccept, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, &f)) {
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

    /** @brief alice asks the played server's person @p remoteUser; it accepts. */
    bool playedAccepts(FakeLinkPeer& peer, quint64* seq, const QString& hexPeer, ProtocolClient& a0, const Account& alice,
                       const QString& remoteUser, const QString& remoteDevice, QVector<FakeLinkPeer::ReceivedItem>* others = nullptr) {
        a0.send(Magic::DmRequest, DmSide::remoteRequest(hexPeer, remoteUser, remoteDevice, false));
        FakeLinkPeer::ReceivedItem req;
        if (!peer.awaitItem(QStringLiteral("dm/req/v1"), &req, 10000, others)) return false;
        const bool first = *seq == 1;
        peer.sendItem((*seq)++, QStringLiteral("dm/accept/v1"),
                      itemBody({ {"id", b64(random(16))}, {"fromUserId", remoteUser}, {"fromName", "playeduser"},
                                 {"fromDeviceId", remoteDevice}, {"toUserId", alice.userId}, {"toDeviceId", a0.deviceId} }), first);
        return awaitWhere(a0, Magic::DmRequestAccept, [&](const QJsonObject& o) { return o.value("fromServer").toString() == hexPeer; }, nullptr);
    }

    /** @brief A message from the played person to @p to (keyed to its reachable devices), naming @p files. */
    static QByteArray playedMessage(const QString& remoteUser, const QString& remoteDevice, const Account& to, const QString& sendId,
                                    const QJsonArray& files = {}) {
        QJsonArray keys;
        for (const QString& d : DmSide::reachable(to)) keys.append(DmSide::keyEntry(d, false));
        QJsonObject m{ {"id", b64(random(16))}, {"sendId", sendId}, {"fromUserId", remoteUser}, {"fromDeviceId", remoteDevice},
                       {"toUserId", to.userId}, {"timestamp", QString::number(QDateTime::currentMSecsSinceEpoch())},
                       {"body", QJsonObject{ {"ciphertext", "ZmlsZQ=="}, {"nonce", DmSide::randomB64(24)} }}, {"keys", keys},
                       {"listVersion", static_cast<qint64>(to.version)} };
        if (!files.isEmpty()) m.insert("files", files);
        return itemBody(m);
    }

    /** @brief One pushed chunk as dm/file/v1 carries it: "SPF1", the header's length, the header, the bytes. */
    static QByteArray fileItem(const QByteArray& fileId, const QString& from, const QString& to, int index, int count, qint64 size,
                               const QByteArray& data) {
        const QByteArray header = itemBody({ {"id", b64(random(16))}, {"fileId", b64(fileId)}, {"fromUserId", from}, {"toUserId", to},
                                             {"index", index}, {"count", count}, {"size", static_cast<double>(size)} });
        QByteArray out("SPF1");
        out.append(static_cast<char>((header.size() >> 8) & 0xff));
        out.append(static_cast<char>(header.size() & 0xff));
        out.append(header);
        out.append(data);
        return out;
    }

    /** @brief Rows @p sql counts on the server @p fx. */
    static int count(ServerFixture& fx, const QString& sql) {
        const auto rows = fx.query(sql);
        return rows.isEmpty() ? -1 : rows.first().value(0).toInt();
    }

private slots:
    void initTestCase() {
        ProtocolCase::initTestCase();
        if (!usable_) return;

        QHash<QString, QString> env{
            {"PLEXUS_TEST_HOOKS", "1"},
            {"SYNAPSYS_APOPTOSIS", "on"},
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

        const QString fpA = ownFingerprint(*adminA_);
        const QString fpB = ownFingerprint(*adminB_);
        hexA_ = hexOf(fpA);
        hexB_ = hexOf(fpB);

        const bool linked = add(*adminA_, QStringLiteral("kestrel"), addressOf(b_.port()), fpB).status == 0
                         && add(*adminB_, QStringLiteral("syntagma"), addressOf(server_.port()), fpA).status == 0;
        if (!linked || !waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up"))
            || !waitState(*adminB_, QStringLiteral("syntagma"), QStringLiteral("up"))) {
            extrasWhy_ = QStringLiteral("the link did not come up");
            return;
        }

        sideA_ = std::make_unique<DmSide>(server_.port(), [this](ProtocolClient& c) {
            Frame login;
            return loginOwner(c, &login) && login.status == 0;
        });
        sideB_ = std::make_unique<DmSide>(b_.port(), [this](ProtocolClient& c) { return b_.loginOwner(c, nullptr); });
        extrasUp_ = true;
    }

    void cleanupTestCase() {
        adminA_.reset();
        adminB_.reset();
        b_.fixture().stop();
        ProtocolCase::cleanupTestCase();
    }

    void membersSeeTheFileLimitAndTheServersOwnName() {
        REQUIRE_ALL();
        QString why;

        Account alice;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        a0.collect(300);

        // The lower of both servers' MAX_ATTACHMENT_MB (25 by default) and a quarter of the queue (64 by default).
        QVERIFY(waitPeer(a0, QStringLiteral("kestrel"), [](const QJsonObject& p) { return p.value("maxFileMb").toInt() == 25; }));

        // B's own name arrives over the link once it is up, for the badge; its icon hash with it (none set here).
        QVERIFY(waitPeer(a0, QStringLiteral("kestrel"), [](const QJsonObject& p) { return !p.value("name").toString().isEmpty(); }));
        QVERIFY(peerNamed(a0, QStringLiteral("kestrel")).contains("iconHash"));

        // A peer with dm/v1 only: no files for it.
        FakeLinkPeer old;
        QVERIFY(playedPeer(old, QStringLiteral("aurora"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1") }));
        QVERIFY(waitPeer(a0, QStringLiteral("aurora"), [](const QJsonObject& p) { return p.value("dm").toBool() && p.value("maxFileMb").toInt() == 0; }));
        ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "aurora"} });
    }

    void aFileGoesBeforeItsMessageAndArrivesWhole() {
        REQUIRE_ALL();
        QString why;
        const auto resume = qScopeGuard([this] {
            ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} });
        });

        Account alice, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, a1, b0, b1;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(a1, alice, 1, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b1, bob, 1, &why), qPrintable(why));
        for (auto* c : { &a0, &a1, &b0, &b1 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));

        // Two pushed chunks' worth and a little: ten stored chunks here, two items on the link.
        const QByteArray blob = random(kLinkChunk + 300 * 1024 + 7);
        const QString id = upload(a0, { {"scope", "dm"}, {"toServer", hexB_}, {"toUserId", bob.userId} }, blob, &why);
        QVERIFY2(!id.isEmpty(), qPrintable(why));

        QString sendId;
        QJsonObject send = DmSide::remoteMessage(alice, a0.deviceId, hexB_, bob, QStringLiteral("d2l0aCBmaWxl"), &sendId);
        send.insert("files", QJsonArray{ id });
        a0.forget();
        a0.send(Magic::DmMessageSend, send);
        Frame queued;
        QVERIFY(a0.await(Magic::DmMessageSendResponse, &queued));
        QVERIFY2(queued.status == 0, qPrintable(describe(queued.payload)));

        // Both of bob's devices get the message; the file is there for each by the derived id, byte for byte.
        for (ProtocolClient* b : { &b0, &b1 })
            QVERIFY2(awaitWhere(*b, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId; }, nullptr,
                                30000), "a device of bob did not get the message with a file");
        const QString parked = parkedId(hexA_, id);
        QCOMPARE(fetch(b0, parked, &why), blob);
        QCOMPARE(fetch(b1, parked, &why), blob);

        // Nobody else on B gets it; the original id names nothing there.
        QVERIFY(fetch(*adminB_, parked, &why).isEmpty());
        QCOMPARE(why, QStringLiteral("NOT_FOUND"));
        QVERIFY(fetch(b0, id, &why).isEmpty());

        // Alice's other device has it at home; the sender hears it was delivered.
        QCOMPARE(fetch(a1, id, &why), blob);
        QVERIFY(awaitWhere(a0, Magic::PlexusDmStatus, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId && o.value("state").toString() == QLatin1String("delivered");
        }, nullptr, 15000));

        // Released by both of bob's devices: gone from B. Released by alice's other device after the delivery: gone from A.
        b0.send(Magic::AttachRelease, { {"attachmentId", parked} });
        b1.send(Magic::AttachRelease, { {"attachmentId", parked} });
        QTRY_VERIFY_WITH_TIMEOUT(b_.fixture().mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(parked)) == 0, 8000);
        a1.send(Magic::AttachRelease, { {"attachmentId", id} });
        QTRY_VERIFY_WITH_TIMEOUT(server_.mongoCount("attachments", QStringLiteral("{_id: '%1'}").arg(id)) == 0, 8000);

        // While the link is down the file waits with its message, and both arrive in order once it is back.
        const QByteArray second = random(kChunk + 5);
        const QString id2 = upload(a0, { {"scope", "dm"}, {"toServer", hexB_}, {"toUserId", bob.userId} }, second, &why);
        QVERIFY2(!id2.isEmpty(), qPrintable(why));
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", true} }).status == 0);
        QString sendId2;
        QJsonObject later = DmSide::remoteMessage(alice, a0.deviceId, hexB_, bob, QStringLiteral("bGF0ZXI="), &sendId2);
        later.insert("files", QJsonArray{ id2 });
        a0.forget();
        a0.send(Magic::DmMessageSend, later);
        QVERIFY(a0.await(Magic::DmMessageSendResponse, &queued));
        QVERIFY2(queued.status == 0, qPrintable(describe(queued.payload)));
        QCOMPARE(countWhere(b0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId2; }, 1500), 0);
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} }).status == 0);
        QVERIFY(awaitWhere(b0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId2; }, nullptr, 40000));
        QCOMPARE(fetch(b0, parkedId(hexA_, id2), &why), second);
    }

    void uploadsAreRefusedWhereTheyCouldNotGo() {
        REQUIRE_ALL();
        QString why;

        Account alice, bob, carol;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        QVERIFY(sideA_->registerAccount(QStringLiteral("carol"), &carol));
        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &b0 }) c->collect(400);

        // No conversation yet: nothing to upload for.
        QVERIFY(upload(a0, { {"scope", "dm"}, {"toServer", hexB_}, {"toUserId", bob.userId} }, random(100), &why).isEmpty());
        QCOMPARE(why, QStringLiteral("NO_DM_SESSION"));

        // Larger than the limit both servers agree on.
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));
        Frame f = ask(a0, Magic::AttachBegin, Magic::AttachBeginResponse,
                      { {"ref", "big"}, {"size", static_cast<qint64>(25) * 1024 * 1024 + 30000}, {"scope", "dm"}, {"toServer", hexB_},
                        {"toUserId", bob.userId} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_TOO_LARGE"));

        // A server that is not linked.
        f = ask(a0, Magic::AttachBegin, Magic::AttachBeginResponse,
                { {"ref", "x"}, {"size", 10}, {"scope", "dm"}, {"toServer", QString(64, QLatin1Char('a'))}, {"toUserId", bob.userId} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_LINKED"));

        // A message naming an id that is no upload of the sender's for this person: a made-up one, and a local file.
        QJsonObject send = DmSide::remoteMessage(alice, a0.deviceId, hexB_, bob, QStringLiteral("eA=="));
        send.insert("files", QJsonArray{ DmSide::randomHex(16) });
        a0.forget();
        f = ask(a0, Magic::DmMessageSend, Magic::DmMessageSendResponse, send);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        const QString channelUpload = upload(a0, { {"scope", "channel"} }, random(100), &why);
        QVERIFY2(!channelUpload.isEmpty(), qPrintable(why));
        send = DmSide::remoteMessage(alice, a0.deviceId, hexB_, bob, QStringLiteral("eA=="));
        send.insert("files", QJsonArray{ channelUpload });
        a0.forget();
        f = ask(a0, Magic::DmMessageSend, Magic::DmMessageSendResponse, send);
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("ATTACHMENT_INVALID"));

        // A peer with dm/v1 only takes no files.
        FakeLinkPeer old;
        QVERIFY(playedPeer(old, QStringLiteral("quarry"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1") }));
        const QString hexOld = hexOf(old.fingerprint());
        quint64 seq = 1;
        QVector<FakeLinkPeer::ReceivedItem> seen;
        QVERIFY(playedAccepts(old, &seq, hexOld, a0, alice, QStringLiteral("777"), QString(32, QLatin1Char('c')), &seen));
        f = ask(a0, Magic::AttachBegin, Magic::AttachBeginResponse,
                { {"ref", "old"}, {"size", 10}, {"scope", "dm"}, {"toServer", hexOld}, {"toUserId", "777"} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_SUPPORTED"));

        // Nor profiles: nothing but the request went to it.
        for (const auto& item : seen + old.takeItems(1500)) QVERIFY2(!item.kind.startsWith("dm/profile"), qPrintable(item.kind));
        ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "quarry"} });
    }

    void aServerMustPushAFileWholeBeforeItsMessageNamesIt() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer fern;
        QVERIFY(playedPeer(fern, QStringLiteral("fernhill"),
                           { QStringLiteral("link/v1"), QStringLiteral("dm/v1"), QStringLiteral("dm/v2") }));
        const QString hexF = hexOf(fern.fingerprint());
        const QString remoteUser = QStringLiteral("9001");
        const QString remoteDevice = QString(32, QLatin1Char('d'));

        Account alice;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        a0.collect(300);
        quint64 seq = 1;
        QVector<FakeLinkPeer::ReceivedItem> seen;
        QVERIFY(playedAccepts(fern, &seq, hexF, a0, alice, remoteUser, remoteDevice, &seen));

        // Alice's profile went once her request was accepted (dm/v2).
        bool profiled = false;
        for (const auto& item : seen + fern.takeItems(1500))
            if (item.kind == QLatin1String("dm/profile/v1")
                && QJsonDocument::fromJson(item.body).object().value("username").toString() == alice.user) profiled = true;
        QVERIFY2(profiled, "no profile went after the acceptance");

        // A message naming a file never pushed: refused, nothing held.
        const QByteArray fileId = random(16);
        const QByteArray blob = random(kLinkChunk + 1000);
        const QJsonArray named{ QJsonObject{ {"fileId", b64(fileId)}, {"size", blob.size()}, {"count", 2} } };
        const QString early = b64(random(16));
        fern.sendItem(seq++, QStringLiteral("dm/msg/v1"), playedMessage(remoteUser, remoteDevice, alice, early, named));
        FakeLinkPeer::ReceivedItem refused;
        QVERIFY2(fern.awaitItem(QStringLiteral("dm/refused/v1"), &refused), "no refusal for an unpushed file");
        QCOMPARE(QJsonDocument::fromJson(refused.body).object().value("error").toString(), QStringLiteral("FILE_MISSING"));
        QCOMPARE(countWhere(a0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == early; }, 1000), 0);

        // Pushed, the first chunk twice (a resend), then the message: held, and the file whole under the derived id.
        fern.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(fileId, remoteUser, alice.userId, 0, 2, blob.size(), blob.left(kLinkChunk)));
        fern.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(fileId, remoteUser, alice.userId, 0, 2, blob.size(), blob.left(kLinkChunk)));
        fern.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(fileId, remoteUser, alice.userId, 1, 2, blob.size(), blob.mid(kLinkChunk)));
        const QString sendId = b64(random(16));
        fern.sendItem(seq++, QStringLiteral("dm/msg/v1"), playedMessage(remoteUser, remoteDevice, alice, sendId, named));
        FakeLinkPeer::ReceivedItem done;
        QVERIFY2(fern.awaitItem(QStringLiteral("dm/done/v1"), &done, 15000), "no done for the message with its file");
        QVERIFY(awaitWhere(a0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId; }, nullptr));
        QCOMPARE(fetch(a0, parkedId(hexF, QString::fromLatin1(fileId.toHex())), &why), blob);

        // A chunk larger than this server takes is no chunk: the message naming it is refused.
        const QByteArray hugeId = random(16);
        const qint64 hugeSize = static_cast<qint64>(26) * 1024 * 1024;
        fern.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(hugeId, remoteUser, alice.userId, 0, 13, hugeSize, random(kLinkChunk)));
        const QString hugeSend = b64(random(16));
        fern.sendItem(seq++, QStringLiteral("dm/msg/v1"),
                      playedMessage(remoteUser, remoteDevice, alice, hugeSend,
                                    QJsonArray{ QJsonObject{ {"fileId", b64(hugeId)}, {"size", static_cast<double>(hugeSize)}, {"count", 13} } }));
        refused = FakeLinkPeer::ReceivedItem();
        QVERIFY(fern.awaitItem(QStringLiteral("dm/refused/v1"), &refused));
        QVERIFY(QString::fromUtf8(refused.body).contains(hugeSend));
        QCOMPARE(QJsonDocument::fromJson(refused.body).object().value("error").toString(), QStringLiteral("FILE_TOO_LARGE"));

        // A hostile profile: cleaned, its broken avatar dropped; one naming nobody who talks with that person is dropped.
        fern.sendItem(seq++, QStringLiteral("dm/profile/v1"),
                      itemBody({ {"id", b64(random(16))}, {"fromUserId", remoteUser}, {"toUserIds", QJsonArray{ alice.userId }},
                                 {"username", "playeduser"}, {"displayName", QStringLiteral("  Fern") + QChar(0x202E) + QStringLiteral("\nPerson ")},
                                 {"avatar", "bm90IGEgcGljdHVyZQ=="} }));
        Frame changed;
        QVERIFY2(awaitWhere(a0, Magic::PlexusProfileChanged, [&](const QJsonObject& o) { return o.value("userId").toString() == remoteUser; }, &changed),
                 "no profile change reached alice");
        QCOMPARE(changed.payload.value("server").toString(), hexF);
        QCOMPARE(changed.payload.value("displayName").toString(), QStringLiteral("Fern Person"));
        QCOMPARE(changed.payload.value("avatarHash").toString(), QString());
        fern.sendItem(seq++, QStringLiteral("dm/profile/v1"),
                      itemBody({ {"id", b64(random(16))}, {"fromUserId", "9002"}, {"toUserIds", QJsonArray{ alice.userId }},
                                 {"username", "stranger"}, {"displayName", "Stranger"} }));
        QCOMPARE(countWhere(a0, Magic::PlexusProfileChanged, [](const QJsonObject& o) { return o.value("userId").toString() == QLatin1String("9002"); }, 1500), 0);

        // The played server forgets its person: alice's conversation ends, told once though the item came twice.
        const QByteArray forget = itemBody({ {"id", b64(random(16))}, {"userId", remoteUser} });
        fern.sendItem(seq++, QStringLiteral("dm/forget/v1"), forget);
        fern.sendItem(seq++, QStringLiteral("dm/forget/v1"), forget);
        QCOMPARE(countWhere(a0, Magic::DmSessionEnd, [&](const QJsonObject& o) {
            return o.value("fromServer").toString() == hexF && o.value("fromUserId").toString() == remoteUser && o.value("forgotten").toBool();
        }, 3000), 1);
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM plexus_remote_profiles p JOIN plexus_links l ON l.link_id = p.link_id "
                                               "WHERE l.alias = 'fernhill'")), 0);
        QVERIFY(fetch(a0, parkedId(hexF, QString::fromLatin1(fileId.toHex())), &why).isEmpty());

        ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "fernhill"} });
    }

    void profilesReachOnlyThoseWhoTalkWithThePerson() {
        REQUIRE_ALL();
        QString why;

        Account alice, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &b0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));

        // Alice names herself and takes a picture: bob, who talks with her, is told.
        b0.forget();
        Frame f = ask(a0, Magic::Update, Magic::UpdateResponse, { {"displayName", QStringLiteral("Alice There")}, {"avatar", QString::fromLatin1(kTinyPng)} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        Frame changed;
        QVERIFY2(awaitWhere(b0, Magic::PlexusProfileChanged, [&](const QJsonObject& o) {
            return o.value("userId").toString() == alice.userId && o.value("displayName").toString() == QLatin1String("Alice There");
        }, &changed, 15000), "bob was not told alice's profile");
        QCOMPARE(changed.payload.value("server").toString(), hexA_);
        QCOMPARE(changed.payload.value("alias").toString(), QStringLiteral("syntagma"));
        QCOMPARE(changed.payload.value("username").toString(), alice.user);
        const QString hash = changed.payload.value("avatarHash").toString();
        QCOMPARE(hash.size(), 64);

        // Fetched by bob; the avatar by its hash, as B rebuilt it.
        f = ask(b0, Magic::PlexusProfilesFetch, Magic::PlexusProfilesFetchResponse, { {"server", hexA_}, {"userIds", QJsonArray{ alice.userId }} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("profiles").toArray().size(), 1);
        QCOMPARE(f.payload.value("profiles").toArray().first().toObject().value("avatarHash").toString(), hash);
        f = ask(b0, Magic::AvatarRequest, Magic::AvatarResponse, { {"hashes", QJsonArray{ hash }} });
        const QString avatar = f.payload.value("avatars").toObject().value(hash).toString();
        QVERIFY2(!avatar.isEmpty(), qPrintable(describe(f.payload)));
        QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(avatar.toLatin1(), QCryptographicHash::Sha256).toHex()), hash);

        // Someone on B who does not talk with her gets neither.
        adminB_->forget();
        f = ask(*adminB_, Magic::PlexusProfilesFetch, Magic::PlexusProfilesFetchResponse, { {"server", hexA_}, {"userIds", QJsonArray{ alice.userId }} });
        QCOMPARE(f.status, quint8(0));
        QCOMPARE(f.payload.value("profiles").toArray().size(), 0);
        f = ask(*adminB_, Magic::AvatarRequest, Magic::AvatarResponse, { {"hashes", QJsonArray{ hash }} });
        QVERIFY(!f.payload.value("avatars").toObject().contains(hash));

        // Bob ends it: his server forgets her profile with the last conversation.
        b0.send(Magic::DmSessionEnd, { {"toServer", hexA_}, {"toUserId", alice.userId} });
        QTRY_COMPARE_WITH_TIMEOUT(count(b_.fixture(), QStringLiteral("SELECT COUNT(*) FROM plexus_remote_profiles WHERE remote_user_id = %1")
                                                     .arg(alice.userId)), 0, 8000);
    }

    void profilesCarryWhatThePersonShares() {
        REQUIRE_ALL();
        QString why;

        Account alice, carol, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideA_->registerAccount(QStringLiteral("carol"), &carol));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, c0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(c0, carol, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &c0, &b0 }) c->collect(400);
        // Carol shows nobody there from the start (a change of it would take her one change in five minutes).
        QVERIFY(ask(c0, Magic::PlexusRequestsSet, Magic::PlexusRequestsSetResponse, { {"profile", "nobody"} }).status == 0);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));
        QVERIFY(establish(c0, carol, b0, bob, hexA_, hexB_));

        // Shared, as by default: bio, status and banner go with alice's profile; the banner by its hash, to bob only.
        b0.forget();
        Frame f = ask(a0, Magic::Update, Magic::UpdateResponse, { {"bio", QStringLiteral("Makes benches")}, {"customStatus", QStringLiteral("At the workshop")},
                                                                 {"banner", QString::fromLatin1(kTinyPng)} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        Frame changed;
        QVERIFY2(awaitWhere(b0, Magic::PlexusProfileChanged, [&](const QJsonObject& o) {
            return o.value("userId").toString() == alice.userId && o.value("bio").toString() == QLatin1String("Makes benches");
        }, &changed, 15000), "bob was not told alice's bio");
        QCOMPARE(changed.payload.value("customStatus").toString(), QStringLiteral("At the workshop"));
        const QString banner = changed.payload.value("bannerHash").toString();
        QCOMPARE(banner.size(), 64);
        f = ask(b0, Magic::PlexusProfilesFetch, Magic::PlexusProfilesFetchResponse, { {"server", hexA_}, {"userIds", QJsonArray{ alice.userId }} });
        QCOMPARE(f.payload.value("profiles").toArray().first().toObject().value("bannerHash").toString(), banner);
        f = ask(b0, Magic::AvatarRequest, Magic::AvatarResponse, { {"hashes", QJsonArray{ banner }} });
        QVERIFY2(!f.payload.value("avatars").toObject().value(banner).toString().isEmpty(), qPrintable(describe(f.payload)));
        f = ask(*adminB_, Magic::AvatarRequest, Magic::AvatarResponse, { {"hashes", QJsonArray{ banner }} });
        QVERIFY(!f.payload.value("avatars").toObject().contains(banner));

        // Nobody: carol's name still goes, her bio, status and banner do not.
        b0.forget();
        f = ask(c0, Magic::Update, Magic::UpdateResponse, { {"displayName", QStringLiteral("Carol There")}, {"bio", QStringLiteral("Paints")},
                                                          {"banner", QString::fromLatin1(kTinyPng)} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY2(awaitWhere(b0, Magic::PlexusProfileChanged, [&](const QJsonObject& o) {
            return o.value("userId").toString() == carol.userId && o.value("displayName").toString() == QLatin1String("Carol There");
        }, &changed, 15000), "bob was not told carol's name");
        QVERIFY2(!changed.payload.contains("bio") && !changed.payload.contains("customStatus") && !changed.payload.contains("bannerHash"),
                 qPrintable(describe(changed.payload)));
    }

    void aMembersBlockDropsWhatThePersonSendsWithoutAWord() {
        REQUIRE_ALL();
        QString why;

        Account alice, bob, erin;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        QVERIFY(sideB_->registerAccount(QStringLiteral("erin"), &erin));
        ProtocolClient a0, b0, e0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(e0, erin, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &b0, &e0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));

        // Bob blocks alice: answered, and every session of his is told, with the server.
        b0.forget();
        Frame f = ask(b0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", hexA_}, {"userId", alice.userId}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("server").toString(), hexA_);
        Frame told;
        QVERIFY(awaitWhere(b0, Magic::BlocksChanged, [&](const QJsonObject& o) { return o.value("server").toString() == hexA_; }, &told));
        QCOMPARE(told.payload.value("userId").toString(), alice.userId);
        QVERIFY(told.payload.value("blocked").toBool());

        // At his next login the list names her with the server.
        ProtocolClient again;
        Frame login;
        QVERIFY(sideB_->login(again, bob, &login));
        bool listed = false;
        for (const QJsonValue& v : login.payload.value("blocks").toArray())
            if (v.toObject().value("server").toString() == hexA_ && v.toObject().value("userId").toString() == alice.userId) listed = true;
        QVERIFY2(listed, qPrintable(describe(login.payload.value("blocks").toObject())));

        // Alice's message looks delivered to her; bob gets nothing.
        QString sendId;
        a0.forget();
        a0.send(Magic::DmMessageSend, DmSide::remoteMessage(alice, a0.deviceId, hexB_, bob, QStringLiteral("aGlkZGVu"), &sendId));
        QVERIFY(awaitWhere(a0, Magic::PlexusDmStatus, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId && o.value("state").toString() == QLatin1String("delivered");
        }, nullptr, 15000));
        QCOMPARE(countWhere(b0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == sendId; }, 1500), 0);

        // Bob cannot write to her.
        b0.forget();
        f = ask(b0, Magic::DmMessageSend, Magic::DmMessageSendResponse, DmSide::remoteMessage(bob, b0.deviceId, hexA_, alice, QStringLiteral("eA==")));
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("BLOCKED_BY_YOU"));

        // Erin blocks her before they ever talk: alice's lookup answers as for nobody, and her request reaches nobody.
        f = ask(e0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", hexA_}, {"userId", alice.userId}, {"blocked", true} });
        QVERIFY(f.status == 0);
        const QJsonObject blocked = lookup(a0, hexB_, erin.user).payload;
        const QJsonObject nobody = lookup(a0, hexB_, QStringLiteral("nobody%1here").arg(QDateTime::currentMSecsSinceEpoch() % 100000)).payload;
        QCOMPARE(blocked.value("status").toString(), QStringLiteral("notFound"));
        QCOMPARE(blocked.keys(), nobody.keys());
        a0.send(Magic::DmRequest, DmSide::remoteRequest(hexB_, erin.userId, e0.deviceId, false));
        QCOMPARE(countWhere(e0, Magic::DmRequest, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == alice.userId; }, 2500), 0);

        // Unblocked: told again.
        e0.forget();
        f = ask(e0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", hexA_}, {"userId", alice.userId}, {"blocked", false} });
        QVERIFY(f.status == 0);
        QVERIFY(awaitWhere(e0, Magic::BlocksChanged, [&](const QJsonObject& o) { return o.value("server").toString() == hexA_ && !o.value("blocked").toBool(); },
                           nullptr));

        // Malformed: a second server key, or a server that is not linked.
        f = ask(e0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", hexA_}, {"toServer", hexA_}, {"userId", alice.userId}, {"blocked", true} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("INVALID_FORMAT"));
        f = ask(e0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", QString(64, QLatin1Char('b'))}, {"userId", alice.userId}, {"blocked", true} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NOT_LINKED"));
    }

    void anOperatorsBlockEndsEveryConversationWithThePerson() {
        REQUIRE_ALL();
        QString why;

        Account alice, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, a1, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(a1, alice, 1, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &a1, &b0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));

        // Bob's profile came with his acceptance: A's operator blocks him by name.
        QTRY_VERIFY_WITH_TIMEOUT(count(server_, QStringLiteral("SELECT COUNT(*) FROM plexus_remote_profiles WHERE remote_user_id = %1").arg(bob.userId)) == 1,
                                 8000);
        adminA_->forget();
        Frame f = ask(*adminA_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"alias", "kestrel"}, {"name", bob.user}, {"blocked", true} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("userId").toString(), bob.userId);
        QCOMPARE(hexOf(f.payload.value("fingerprint").toString()), hexB_);

        // Both of alice's devices hear it ended, by the server.
        for (ProtocolClient* a : { &a0, &a1 }) {
            Frame ended;
            QVERIFY2(awaitWhere(*a, Magic::DmSessionEnd, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, &ended),
                     "a device of alice did not hear the operator's block");
            QCOMPARE(ended.payload.value("by").toString(), QStringLiteral("server"));
            QCOMPARE(ended.payload.value("fromServer").toString(), hexB_);
        }
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE remote_user_id = %1").arg(bob.userId)), 0);

        // The page lists him; the audit log has it.
        bool shown = false;
        for (const QJsonValue& v : page(*adminA_).value("blockedUsers").toArray())
            if (v.toObject().value("userId").toString() == bob.userId && v.toObject().value("name").toString() == bob.user) shown = true;
        QVERIFY(shown);
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM audit_log WHERE action = 'plexus.user_block'")), 1);

        // His messages are refused, alice's lookup finds nobody, and his new request reaches nobody.
        QString sendId;
        b0.forget();
        b0.send(Magic::DmMessageSend, DmSide::remoteMessage(bob, b0.deviceId, hexA_, alice, QStringLiteral("eA=="), &sendId));
        QVERIFY(awaitWhere(b0, Magic::PlexusDmStatus, [&](const QJsonObject& o) {
            return o.value("sendId").toString() == sendId && o.value("state").toString() == QLatin1String("refused");
        }, nullptr, 15000));
        QCOMPARE(lookup(a0, hexB_, bob.user).payload.value("status").toString(), QStringLiteral("notFound"));
        b0.send(Magic::DmRequest, DmSide::remoteRequest(hexA_, alice.userId, a0.deviceId, false));
        QCOMPARE(countWhere(a0, Magic::DmRequest, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, 2500), 0);

        // Unblocked by id.
        f = ask(*adminA_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse,
                { {"fingerprint", hexB_}, {"userId", bob.userId}, {"blocked", false} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM audit_log WHERE action = 'plexus.user_unblock'")), 1);

        // A name nobody here knows, and a member without the right.
        f = ask(*adminA_, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"alias", "kestrel"}, {"name", "unheardof"}, {"blocked", true} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NAME_UNKNOWN"));
        f = ask(a0, Magic::PlexusUserBlock, Magic::PlexusUserBlockResponse, { {"alias", "kestrel"}, {"userId", bob.userId}, {"blocked", true} });
        QCOMPARE(f.payload.value("error").toString(), QStringLiteral("NO_PERMISSION"));
    }

    void aDeletedAccountIsForgottenOnTheLinkedServer() {
        REQUIRE_ALL();
        QString why;

        Account alice, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &b0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));
        QTRY_VERIFY_WITH_TIMEOUT(count(server_, QStringLiteral("SELECT COUNT(*) FROM plexus_remote_profiles WHERE remote_user_id = %1").arg(bob.userId)) == 1,
                                 8000);

        // Bob deletes his account: alice hears the conversation is gone, and A keeps nothing of him.
        b0.send(Magic::AccountDelete, { {"current", bob.pass}, {"removeMessages", false}, {"removeMetadata", false} });
        Frame ended;
        QVERIFY2(awaitWhere(a0, Magic::DmSessionEnd, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, &ended, 15000),
                 "alice was not told bob is gone");
        QVERIFY(ended.payload.value("forgotten").toBool());
        QVERIFY(!ended.payload.contains("by"));
        deletedEnd_ = ended.payload;
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE remote_user_id = %1").arg(bob.userId)), 0);
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM plexus_remote_profiles WHERE remote_user_id = %1").arg(bob.userId)), 0);
    }

    void anApoptosisEraseIsToldAsADeletionAndLeavesNoPlexusRows() {
        REQUIRE_ALL();
        QString why;
        const auto resume = qScopeGuard([this] {
            ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} });
        });

        Account alice, bob, other;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        QVERIFY(sideA_->registerAccount(QStringLiteral("other"), &other));

        // Bob arms a code at a login.
        const QString code = QString::fromLatin1(QCryptographicHash::hash((bob.user + " code").toUtf8(), QCryptographicHash::Sha256).toHex());
        {
            ProtocolClient arm;
            QVERIFY(arm.open(b_.port(), &why));
            Frame f = ask(arm, Magic::Login, Magic::LoginResponse, { {"username", bob.user}, {"password", bob.pass}, {"apoptosis", code}, {"apoptosisOwn", true} });
            QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
            QCOMPARE(f.payload.value("apoptosis").toObject().value("state").toString(), QStringLiteral("code"));
        }

        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &b0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));

        // Everything Plexus keeps of bob on B: a conversation, a send waiting (A paused), a block, a profile sent, the setting off.
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", true} }).status == 0);
        b0.forget();
        Frame f = ask(b0, Magic::DmMessageSend, Magic::DmMessageSendResponse, DmSide::remoteMessage(bob, b0.deviceId, hexA_, alice, QStringLiteral("d2FpdA==")));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(ask(b0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", hexA_}, {"userId", other.userId}, {"blocked", true} }).status == 0);
        QVERIFY(ask(b0, Magic::PlexusRequestsSet, Magic::PlexusRequestsSetResponse, { {"mode", "off"} }).status == 0);
        ServerFixture& fb = b_.fixture();
        const QString id = bob.userId;
        QCOMPARE(count(fb, QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE local_user_id = %1").arg(id)), 1);
        QCOMPARE(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_dm_sent WHERE from_user_id = %1").arg(id)), 1);
        QCOMPARE(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_member_blocks WHERE local_user_id = %1").arg(id)), 1);
        QVERIFY(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_profile_sent WHERE user_id = %1").arg(id)) >= 1);
        QVERIFY(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_queue WHERE owner_user_id = %1").arg(id)) >= 1);

        // The code typed where the password goes: an ordinary login, everything above gone.
        ProtocolClient forced;
        QVERIFY(forced.open(b_.port(), &why));
        f = ask(forced, Magic::Login, Magic::LoginResponse, { {"username", bob.user}, {"password", code} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(f.payload.value("erased").toInt(-1), 1);
        // The erase runs just after the answer: what it leaves is looked at once it is done.
        const auto setting = [&] {
            const auto rows = fb.query(QStringLiteral("SELECT plexus_requests FROM users WHERE user_id = %1").arg(id));
            return rows.isEmpty() ? QString() : rows.first().value(0).toString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(count(fb, QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE local_user_id = %1").arg(id)), 0, 10000);
        QTRY_COMPARE_WITH_TIMEOUT(setting(), QStringLiteral("linked"), 5000);
        QCOMPARE(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_dm_sent WHERE from_user_id = %1").arg(id)), 0);
        QCOMPARE(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_member_blocks WHERE local_user_id = %1").arg(id)), 0);
        QCOMPARE(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_profile_sent WHERE user_id = %1").arg(id)), 0);
        QTRY_COMPARE_WITH_TIMEOUT(count(fb, QStringLiteral("SELECT COUNT(*) FROM plexus_queue WHERE owner_user_id = %1").arg(id)), 0, 5000);

        // Once the link is back, alice is told exactly as for a deleted account; what he queued never arrives.
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} }).status == 0);
        Frame ended;
        QVERIFY2(awaitWhere(a0, Magic::DmSessionEnd, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, &ended, 30000),
                 "alice was not told bob's account is gone");
        QVERIFY(ended.payload.value("forgotten").toBool());
        if (!deletedEnd_.isEmpty()) QCOMPARE(ended.payload.keys(), deletedEnd_.keys());
        QCOMPARE(countWhere(a0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("fromUserId").toString() == bob.userId; }, 2000), 0);
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE remote_user_id = %1").arg(bob.userId)), 0);
    }

    void aBanDropsQueuedItemsAndTellsNothing() {
        REQUIRE_ALL();
        QString why;
        const auto resume = qScopeGuard([this] {
            ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} });
        });

        Account alice, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &b0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));

        // A message waits behind a paused link; the operator bans alice.
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", true} }).status == 0);
        QString sendId;
        a0.forget();
        Frame f = ask(a0, Magic::DmMessageSend, Magic::DmMessageSendResponse,
                      DmSide::remoteMessage(alice, a0.deviceId, hexB_, bob, QStringLiteral("YmFubmVk"), &sendId));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY(count(server_, QStringLiteral("SELECT COUNT(*) FROM plexus_queue WHERE owner_user_id = %1").arg(alice.userId)) >= 1);
        adminA_->forget();
        f = ask(*adminA_, Magic::UserMgmtAction, Magic::UserMgmtActionResponse, { {"action", "ban"}, {"userId", alice.userId} });
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) FROM plexus_queue WHERE owner_user_id = %1").arg(alice.userId)), 0);

        // Back up: nothing of hers arrives, and bob's conversation is not ended.
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} }).status == 0);
        QVERIFY(waitState(*adminA_, QStringLiteral("kestrel"), QStringLiteral("up")));
        for (const Frame& frame : b0.collect(4000)) {
            QVERIFY(!(frame.magic == Magic::DmMessageReceive && frame.payload.value("sendId").toString() == sendId));
            QVERIFY(!(frame.magic == Magic::DmSessionEnd && frame.payload.value("fromUserId").toString() == alice.userId));
        }
        QCOMPARE(count(b_.fixture(), QStringLiteral("SELECT COUNT(*) FROM dm_remote_sessions WHERE local_user_id = %1").arg(bob.userId)), 1);
    }

    void oneMembersQueuedItemsStopAtAThousandPerLink() {
        REQUIRE_ALL();
        QString why;

        Account alice, carol, bob;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        QVERIFY(sideA_->registerAccount(QStringLiteral("carol"), &carol));
        QVERIFY(sideB_->registerAccount(QStringLiteral("bob"), &bob));
        ProtocolClient a0, c0, b0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(c0, carol, 0, &why), qPrintable(why));
        QVERIFY2(sideB_->connect(b0, bob, 0, &why), qPrintable(why));
        for (auto* c : { &a0, &c0, &b0 }) c->collect(400);
        QVERIFY(establish(a0, alice, b0, bob, hexA_, hexB_));
        QVERIFY(establish(c0, carol, b0, bob, hexA_, hexB_));

        // Behind a paused link; the rows the case adds go before it is resumed, however the case ends.
        const QString mine = QStringLiteral("FROM plexus_queue WHERE owner_user_id = %1").arg(alice.userId);
        const auto resume = qScopeGuard([&] {
            server_.query(QStringLiteral("DELETE %1 AND seq >= 4000000000").arg(mine));
            ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", false} });
        });
        QVERIFY(ask(*adminA_, Magic::PlexusLinkPause, Magic::PlexusLinkPauseResponse, { {"alias", "kestrel"}, {"paused", true} }).status == 0);
        const auto send = [&](ProtocolClient& c, const Account& from, const char* tag) {
            c.forget();
            const Frame f = ask(c, Magic::DmMessageSend, Magic::DmMessageSendResponse,
                                DmSide::remoteMessage(from, c.deviceId, hexB_, bob, QString::fromLatin1(tag)));
            return f.status == 0 ? QStringLiteral("OK") : f.payload.value("error").toString();
        };
        QCOMPARE(send(a0, alice, "Zmlyc3Q="), QStringLiteral("OK"));
        const int perSend = count(server_, QStringLiteral("SELECT COUNT(*) ") + mine);
        QVERIFY(perSend >= 1);

        // Her share filled to one send short of 1,000 items: that send goes, the next is refused.
        server_.query(QStringLiteral("INSERT INTO plexus_queue (link_id, seq, kind, body, body_hash, created_at, expires_at, owner_user_id) "
                                     "SELECT q.link_id, 4000000000 + s.seq, 'dm/msg/v1', 'x', UNHEX(SHA2('x', 256)), 0, 99999999999999, %1 "
                                     "FROM seq_1_to_%2 s, (SELECT link_id %3 LIMIT 1) q")
                          .arg(alice.userId).arg(1000 - 2 * perSend).arg(mine));
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) ") + mine), 1000 - perSend);
        QCOMPARE(send(a0, alice, "bGFzdA=="), QStringLiteral("OK"));
        QCOMPARE(count(server_, QStringLiteral("SELECT COUNT(*) ") + mine), 1000);
        QCOMPARE(send(a0, alice, "b25lIHRvbyBtYW55"), QStringLiteral("PEER_UNREACHABLE"));

        // Another member's share is their own.
        QCOMPARE(send(c0, carol, "Y2Fyb2w="), QStringLiteral("OK"));
    }

    void chunksPushedWithoutTheirMessageAreCappedLikeFiles() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer heron;
        QVERIFY(playedPeer(heron, QStringLiteral("heron"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1"), QStringLiteral("dm/v2") }));
        const QString hexH = hexOf(heron.fingerprint());
        const QString remoteUser = QStringLiteral("9101");
        const QString remoteDevice = QString(32, QLatin1Char('e'));

        Account alice;
        QVERIFY(sideA_->registerAccount(QStringLiteral("alice"), &alice));
        ProtocolClient a0;
        QVERIFY2(sideA_->connect(a0, alice, 0, &why), qPrintable(why));
        a0.collect(300);
        quint64 seq = 1;
        QVERIFY(playedAccepts(heron, &seq, hexH, a0, alice, remoteUser, remoteDevice));
        const QString byRemote = QStringLiteral("{fromRemoteUser: NumberLong('%1')}").arg(remoteUser);

        // Only the second chunk of each file, never a message: forty files are taken from one person, the next is not.
        const qint64 size = kLinkChunk + 10;
        QByteArray lastId;
        for (int i = 0; i < 41; ++i) {
            lastId = random(16);
            heron.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(lastId, remoteUser, alice.userId, 1, 2, size, random(10)));
        }
        heron.takeItems(1500);
        QTRY_COMPARE_WITH_TIMEOUT(server_.mongoCount("attachment_chunks", byRemote), qint64(40), 10000);

        // The message naming the one refused is refused for the cap, once.
        const QString sendId = b64(random(16));
        heron.sendItem(seq++, QStringLiteral("dm/msg/v1"),
                       playedMessage(remoteUser, remoteDevice, alice, sendId,
                                     QJsonArray{ QJsonObject{ {"fileId", b64(lastId)}, {"size", static_cast<double>(size)}, {"count", 2} } }));
        FakeLinkPeer::ReceivedItem refused;
        QVERIFY(heron.awaitItem(QStringLiteral("dm/refused/v1"), &refused));
        QCOMPARE(QJsonDocument::fromJson(refused.body).object().value("sendId").toString(), sendId);
        QCOMPARE(QJsonDocument::fromJson(refused.body).object().value("error").toString(), QStringLiteral("MAILBOX_FULL"));

        // The bytes of a link count unfinished files too (PLEXUS_FILES_MAX_MB is 3 here): a whole first chunk of another
        // person's file fits, a second does not.
        const QString otherUser = QStringLiteral("9102");
        QVERIFY(playedAccepts(heron, &seq, hexH, a0, alice, otherUser, remoteDevice));
        const QString byOther = QStringLiteral("{fromRemoteUser: NumberLong('%1')}").arg(otherUser);
        heron.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(random(16), otherUser, alice.userId, 0, 2, size, random(kLinkChunk)));
        heron.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(random(16), otherUser, alice.userId, 0, 2, size, random(kLinkChunk)));
        heron.takeItems(2000);
        QTRY_COMPARE_WITH_TIMEOUT(server_.mongoCount("attachment_chunks", byOther), qint64(8), 10000);
        QTest::qWait(500);
        QCOMPARE(server_.mongoCount("attachment_chunks", byOther), qint64(8));

        ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "heron"} });
        QTRY_COMPARE_WITH_TIMEOUT(server_.mongoCount("attachment_chunks", byRemote), qint64(0), 10000);
    }

    void aBlockedSenderGetsTheAnswersAnUnblockedOneGets() {
        REQUIRE_ALL();
        QString why;

        FakeLinkPeer ibis;
        QVERIFY(playedPeer(ibis, QStringLiteral("ibis"), { QStringLiteral("link/v1"), QStringLiteral("dm/v1"), QStringLiteral("dm/v2") }));
        const QString hexI = hexOf(ibis.fingerprint());
        const QString remoteUser = QStringLiteral("9201");
        const QString remoteDevice = QString(32, QLatin1Char('f'));

        // Two members who talk with the played person; one of them blocks it.
        Account open, closed;
        QVERIFY(sideA_->registerAccount(QStringLiteral("open"), &open));
        QVERIFY(sideA_->registerAccount(QStringLiteral("closed"), &closed));
        ProtocolClient o0, c0;
        QVERIFY2(sideA_->connect(o0, open, 0, &why), qPrintable(why));
        QVERIFY2(sideA_->connect(c0, closed, 0, &why), qPrintable(why));
        for (auto* c : { &o0, &c0 }) c->collect(300);
        quint64 seq = 1;
        QVERIFY(playedAccepts(ibis, &seq, hexI, o0, open, remoteUser, remoteDevice));
        QVERIFY(playedAccepts(ibis, &seq, hexI, c0, closed, remoteUser, remoteDevice));
        QVERIFY(ask(c0, Magic::BlockSet, Magic::BlockSetResponse, { {"server", hexI}, {"userId", remoteUser}, {"blocked", true} }).status == 0);
        ibis.takeItems(800);

        // What the played server hears back for one message to each, with the send's own id taken out.
        const auto answerFor = [&](const Account& to, const QByteArray& body) {
            ibis.sendItem(seq++, QStringLiteral("dm/msg/v1"), body);
            QJsonObject back;
            for (int tries = 0; tries < 20 && back.isEmpty(); ++tries)
                for (const auto& item : ibis.takeItems(500)) {
                    if (item.kind != QLatin1String("dm/done/v1") && item.kind != QLatin1String("dm/refused/v1")) continue;
                    QJsonObject o = QJsonDocument::fromJson(item.body).object();
                    o.remove("id");
                    o.remove("sendId");
                    o.remove("toUserId");
                    if (item.kind == QLatin1String("dm/done/v1")) o = QJsonObject{ {"done", true} };
                    back = o;
                }
            Q_UNUSED(to);
            return back;
        };
        const auto both = [&](const std::function<QByteArray(const Account&)>& make) {
            const QJsonObject a = answerFor(open, make(open));
            const QJsonObject b = answerFor(closed, make(closed));
            if (a != b) qWarning().noquote() << "unblocked:" << describe(a) << "blocked:" << describe(b);
            return a == b && !a.isEmpty() ? a : QJsonObject();
        };

        // A file never pushed.
        const QJsonObject missing = both([&](const Account& to) {
            return playedMessage(remoteUser, remoteDevice, to, b64(random(16)),
                                 QJsonArray{ QJsonObject{ {"fileId", b64(random(16))}, {"size", 100}, {"count", 1} } });
        });
        QCOMPARE(missing.value("error").toString(), QStringLiteral("FILE_MISSING"));

        // Keys for a stale list.
        const QJsonObject stale = both([&](const Account& to) {
            Account old = to;
            old.version = to.version + 7;
            return playedMessage(remoteUser, remoteDevice, old, b64(random(16)));
        });
        QCOMPARE(stale.value("error").toString(), QStringLiteral("DEVICES_CHANGED"));

        // A whole file and its message: delivered, as it looks (the blocked one's goes nowhere).
        const QJsonObject withFile = both([&](const Account& to) {
            const QByteArray fileId = random(16);
            ibis.sendItem(seq++, QStringLiteral("dm/file/v1"), fileItem(fileId, remoteUser, to.userId, 0, 1, 50, random(50)));
            return playedMessage(remoteUser, remoteDevice, to, b64(random(16)),
                                 QJsonArray{ QJsonObject{ {"fileId", b64(fileId)}, {"size", 50}, {"count", 1} } });
        });
        QVERIFY(withFile.value("done").toBool());
        QCOMPARE(countWhere(c0, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("fromServer").toString() == hexI; }, 800), 0);

        // Offline with no mailbox: refused alike.
        for (auto* c : { &o0, &c0 }) {
            c->send(Magic::DmMailboxPrefUpdate, { {"enabled", false} });
            c->collect(500);
            c->close();
        }
        QTest::qWait(500);
        const QJsonObject offline = both([&](const Account& to) { return playedMessage(remoteUser, remoteDevice, to, b64(random(16))); });
        QCOMPARE(offline.value("error").toString(), QStringLiteral("RECIPIENT_OFFLINE_NO_MAILBOX"));

        ask(*adminA_, Magic::PlexusLinkRemove, Magic::PlexusLinkRemoveResponse, { {"alias", "ibis"} });
    }

    void aDatabaseTheServerBeforeLeftComesUpIntact() {
        REQUIRE_ALL();

        // Run by hand: SYNAPSYS_SERVER_BIN_PREVIOUS names a server of the migration before (48). Without it, nothing is
        // checked here (not a skip: the part's other cases are what the suite runs).
        const QString previous = qEnvironmentVariable("SYNAPSYS_SERVER_BIN_PREVIOUS");
        if (previous.isEmpty()) {
            qInfo("SYNAPSYS_SERVER_BIN_PREVIOUS is not set: the migration from the server before is not checked");
            return;
        }
        QString why;

        // The binary the fixture starts is a link, pointed at the old server first and at this one for the restart; its
        // .env and assets are this build's.
        QTemporaryDir bin;
        QVERIFY(bin.isValid());
        const QString current = server_.binary();
        const QString dir = QFileInfo(current).absolutePath();
        QVERIFY(QFile::copy(dir + "/.env", bin.path() + "/.env"));
        QVERIFY(QFile::link(dir + "/assets", bin.path() + "/assets"));
        const QString exe = bin.path() + "/SynapSYS-Server";
        QVERIFY(QFile::link(previous, exe));
        const QByteArray saved = qgetenv("SYNAPSYS_SERVER_BIN");
        qputenv("SYNAPSYS_SERVER_BIN", exe.toLocal8Bit());
        ExtraServer old;
        const bool started = old.start({ {"SERVER_IDENTITY_SEED_B64", freshSeed()}, {"QUERY_RATE_LIMIT", "100000"} }, &why);
        qputenv("SYNAPSYS_SERVER_BIN", saved);
        QVERIFY2(started, qPrintable(why));
        const auto stopOld = qScopeGuard([&] { old.fixture().stop(); });

        // On the old server: a member, a conversation with a played server's person, items queued for it, a message from
        // it held in the mailbox and the member's own copy for its other device.
        ProtocolClient admin;
        QVERIFY(old.loginOwner(admin, &why));
        admin.collect(300);
        FakeLinkPeer peer;
        QVERIFY(add(admin, QStringLiteral("jay"), QStringLiteral("127.0.0.1:9"), peer.fingerprint()).status == 0);
        peer.setFeatures({ QStringLiteral("link/v1"), QStringLiteral("dm/v1") });
        QVERIFY2(peer.open(old.port(), &why) && peer.hello(&why), qPrintable(why));
        const QString hexP = hexOf(peer.fingerprint());
        const QString remoteUser = QStringLiteral("9301");
        const QString remoteDevice = QString(32, QLatin1Char('a'));

        DmSide side(old.port(), [&](ProtocolClient& c) { return old.loginOwner(c, nullptr); });
        Account m;
        QVERIFY(side.registerAccount(QStringLiteral("migrant"), &m));
        ProtocolClient m0, m1;
        QVERIFY2(side.connect(m0, m, 0, &why), qPrintable(why));
        QVERIFY2(side.connect(m1, m, 1, &why), qPrintable(why));
        for (auto* c : { &m0, &m1 }) c->collect(300);
        quint64 seq = 1;
        QVERIFY(playedAccepts(peer, &seq, hexP, m0, m, remoteUser, remoteDevice));
        m1.close();
        Account remote;
        remote.userId = remoteUser;
        remote.listed = { remoteDevice };
        remote.withSpk = { remoteDevice };
        remote.version = 1;
        QString queuedSend;
        Frame f = ask(m0, Magic::DmMessageSend, Magic::DmMessageSendResponse,
                      DmSide::remoteMessage(m, m0.deviceId, hexP, remote, QStringLiteral("cXVldWVk"), &queuedSend));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        FakeLinkPeer::ReceivedItem msg;
        QVERIFY(peer.awaitItem(QStringLiteral("dm/msg/v1"), &msg, 10000, nullptr, false));
        m0.close();
        const QString heldSend = b64(random(16));
        peer.sendItem(seq++, QStringLiteral("dm/msg/v1"), playedMessage(remoteUser, remoteDevice, m, heldSend));
        QTest::qWait(1500);
        peer.close();

        ServerFixture& fx = old.fixture();
        const auto rows = [&](const QString& sql) { return count(fx, sql); };
        const int sessions = rows("SELECT COUNT(*) FROM dm_remote_sessions");
        const int queued = rows("SELECT COUNT(*) FROM plexus_queue");
        const int mailbox = rows("SELECT COUNT(*) FROM dm_message_mailbox WHERE from_link_id IS NOT NULL OR copy_to_link_id IS NOT NULL");
        const int users = rows("SELECT COUNT(*) FROM users");
        QCOMPARE(sessions, 1);
        QVERIFY(queued >= 1);
        QVERIFY(mailbox >= 2);

        // This server on the same databases: migration 49, every row as it was, every seal holding.
        QFile::remove(exe);
        QVERIFY(QFile::link(current, exe));
        QVERIFY2(fx.restart(&why), qPrintable(why));
        QCOMPARE(rows("SELECT COUNT(*) FROM dm_remote_sessions"), sessions);
        QCOMPARE(rows("SELECT COUNT(*) FROM plexus_queue"), queued);
        QCOMPARE(rows("SELECT COUNT(*) FROM plexus_queue WHERE owner_user_id IS NOT NULL"), 0);
        QCOMPARE(rows("SELECT COUNT(*) FROM dm_message_mailbox WHERE from_link_id IS NOT NULL OR copy_to_link_id IS NOT NULL"), mailbox);
        QCOMPARE(rows("SELECT COUNT(*) FROM users"), users);
        QCOMPARE(rows("SELECT COUNT(*) FROM plexus_member_blocks"), 0);
        QVERIFY2(!fx.serverOutput().contains(QStringLiteral("[INTEGRITY]")), qPrintable(fx.serverOutput().right(2000)));

        // The conversation still reads as accepted, the held message and the copy arrive, the queued item still goes.
        ProtocolClient back, other;
        QVERIFY2(side.connect(back, m, 0, &why), qPrintable(why));
        QVERIFY(awaitWhere(back, Magic::DmMessageReceive, [&](const QJsonObject& o) { return o.value("sendId").toString() == heldSend; }, nullptr));
        QVERIFY2(side.connect(other, m, 1, &why), qPrintable(why));
        QVERIFY(awaitWhere(other, Magic::DmMessageSentCopy, [&](const QJsonObject& o) { return o.value("sendId").toString() == queuedSend; }, nullptr));
        QVERIFY2(peer.open(old.port(), &why) && peer.hello(&why), qPrintable(why));
        FakeLinkPeer::ReceivedItem again;
        QVERIFY2(peer.awaitItem(QStringLiteral("dm/msg/v1"), &again, 15000), "the item queued before the upgrade did not go");
        f = ask(back, Magic::DmMessageSend, Magic::DmMessageSendResponse, DmSide::remoteMessage(m, back.deviceId, hexP, remote, QStringLiteral("YWZ0ZXI=")));
        QVERIFY2(f.status == 0, qPrintable(describe(f.payload)));
        QVERIFY2(!fx.serverOutput().contains(QStringLiteral("[INTEGRITY]")), qPrintable(fx.serverOutput().right(2000)));
    }
};

QTEST_MAIN(TestProtocolPlexusDm3)
#include "tst_protocol_plexus_dm3.moc"
