/**
 * @file tst_syncpeer.cpp
 * @brief Sibling catch-up: the hello handshake under SK, the entry streams both ways, and tamper,
 *        truncation, replay and wrong-key failures.
 */

#include <QtTest>
#include <sodium.h>

#include "src/network/SyncChain.h"
#include "src/network/SyncPeer.h"

using namespace synapsys::network;
using Role = SyncPeer::Role;
using Status = SyncPeer::Status;
using Kind = SyncCrypto::Kind;

namespace {
    const QString kAsker = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kGiver = QStringLiteral("fedcba9876543210fedcba9876543210");

    QByteArray randomBytes(int n) {
        QByteArray k(n, '\0');
        randombytes_buf(k.data(), static_cast<size_t>(n));
        return k;
    }

    /** @brief Runs both hellos; true when both sides are open. */
    bool handshake(SyncPeer& asker, SyncPeer& giver) {
        const QByteArray h1 = asker.hello();
        if (h1.isEmpty() || !giver.acceptHello(h1)) return false;
        const QByteArray h2 = giver.hello();
        if (h2.isEmpty() || !asker.acceptHello(h2)) return false;
        return asker.status() == Status::Open && giver.status() == Status::Open;
    }

    /** @brief Every payload @p from has, into @p to. */
    Status pump(SyncPeer& from, SyncPeer& to) {
        Status s = to.status();
        while (from.hasPending()) s = to.consume(from.next());
        return s;
    }
}

class TestSyncPeer : public QObject {
    Q_OBJECT

    QByteArray sk_;
    QMap<QString, SyncEntry::Head> askerHeads_;
    QMap<QString, SyncEntry::Head> giverHeads_;

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
    }

    void init() {
        sk_ = randomBytes(32);
        askerHeads_ = { { kAsker, { 3, randomBytes(32) } } };
        giverHeads_ = { { kAsker, { 3, askerHeads_.value(kAsker).hash } }, { kGiver, { 9, randomBytes(32) } } };
    }

    void handshakeAndStreamsBothWays() {
        SyncPeer asker(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        SyncPeer giver(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(giver.hello().isEmpty());   // the asker opens
        QVERIFY(handshake(asker, giver));
        QCOMPARE(asker.peerHeads(), giverHeads_);
        QCOMPARE(giver.peerHeads(), askerHeads_);

        // What the asker lacks, by heads.
        SyncChain giverChain;
        giverChain.adoptSnapshotHeads(giverHeads_);
        const auto lacks = giverChain.aheadOf(giver.peerHeads());
        QCOMPARE(lacks.size(), 1);
        QCOMPARE(lacks.value(kGiver).from, 1ull);

        // Entries of every size up to the limit, split across payloads where needed.
        const QList<QByteArray> sent{ "{\"a\":1}", randomBytes(300 * 1024), QByteArray(), randomBytes(SyncCrypto::kMaxPlainBytes) };
        QVERIFY(giver.push(Kind::Item, sent.at(0)));
        QVERIFY(giver.push(Kind::Message, sent.at(1)));
        QVERIFY(giver.push(Kind::Tombstone, sent.at(2)));
        QVERIFY(giver.push(Kind::SnapshotPage, sent.at(3)));
        QVERIFY(!giver.push(Kind::Item, QByteArray(SyncCrypto::kMaxPlainBytes + 1, 'x')));
        giver.finish();
        QVERIFY(!giver.push(Kind::Item, "late"));

        int payloads = 0;
        while (giver.hasPending()) {
            const QByteArray p = giver.next();
            QVERIFY(p.size() <= SyncPeer::kMaxPayloadBytes);
            QCOMPARE(asker.consume(p), Status::Open);   // the asker has not ended its own stream yet
            ++payloads;
        }
        QVERIFY(payloads > 8);   // ~1.3 MiB in payloads of at most 160 KiB
        QVERIFY(asker.confirmed());
        QVERIFY(asker.peerEnded());
        const QList<SyncPeer::Entry> got = asker.takeEntries();
        QCOMPARE(got.size(), 4);
        for (int i = 0; i < 4; ++i) QCOMPARE(got.at(i).plaintext, sent.at(i));
        QCOMPARE(got.at(1).kind, Kind::Message);
        QCOMPARE(got.at(3).kind, Kind::SnapshotPage);

        // The asker's stream, even empty, confirms it to the giver and ends the session.
        QVERIFY(!giver.confirmed());
        asker.push(Kind::Item, "{\"b\":2}");
        asker.finish();
        QCOMPARE(pump(asker, giver), Status::Finished);
        QVERIFY(giver.confirmed());
        QCOMPARE(giver.takeEntries().size(), 1);
        QCOMPARE(asker.status(), Status::Finished);
    }

    void wrongKeyOrVersionFails() {
        SyncPeer asker(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        SyncPeer outsider(randomBytes(32), 2, kGiver, kAsker, Role::Giver, {});
        QVERIFY(!outsider.acceptHello(asker.hello()));
        QCOMPARE(outsider.status(), Status::Failed);

        SyncPeer asker2(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        SyncPeer older(sk_, 1, kGiver, kAsker, Role::Giver, {});
        QVERIFY(!older.acceptHello(asker2.hello()));

        // A giver without SK cannot answer: the asker refuses its hello.
        SyncPeer asker3(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        SyncPeer fake(randomBytes(32), 2, kGiver, kAsker, Role::Giver, {});
        QVERIFY(!asker3.hello().isEmpty());
        // The fake cannot open h1, so it makes up a hello of its own.
        SyncPeer fakeAsker(randomBytes(32), 2, kAsker, kGiver, Role::Asker, {});
        fake.acceptHello(fakeAsker.hello());
        QVERIFY(!asker3.acceptHello(fake.hello()));
        QCOMPARE(asker3.status(), Status::Failed);

        // A hello for another pair of devices.
        SyncPeer asker4(sk_, 2, kAsker, kGiver, Role::Asker, {});
        SyncPeer third(sk_, 2, QString(32, QLatin1Char('c')), kAsker, Role::Giver, {});
        QVERIFY(!third.acceptHello(asker4.hello()));
    }

    void tamperedHelloFails() {
        SyncPeer asker(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        QByteArray h1 = asker.hello();
        QJsonObject o = QJsonDocument::fromJson(h1).object();
        QByteArray sealed = QByteArray::fromBase64(o["heads"].toString().toLatin1());
        sealed[0] = static_cast<char>(sealed[0] ^ 1);
        o["heads"] = QString::fromLatin1(sealed.toBase64());
        SyncPeer giver(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(!giver.acceptHello(QJsonDocument(o).toJson()));

        // Another nonce than the one it was sealed with.
        o = QJsonDocument::fromJson(h1).object();
        o["n"] = QString::fromLatin1(randomBytes(SyncPeer::kNonceBytes).toBase64());
        SyncPeer giver2(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(!giver2.acceptHello(QJsonDocument(o).toJson()));

        SyncPeer giver3(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(!giver3.acceptHello("{\"t\":\"bye\"}"));
        SyncPeer giver4(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(!giver4.acceptHello(QByteArray(SyncPeer::kMaxHelloBytes + 1, '{')));
    }

    void replayedHellosFail() {
        // An old giver hello does not answer a new asker hello: it names the old nonce.
        SyncPeer asker1(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        SyncPeer giver1(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(giver1.acceptHello(asker1.hello()));
        const QByteArray oldReply = giver1.hello();

        SyncPeer asker2(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        asker2.hello();
        QVERIFY(!asker2.acceptHello(oldReply));

        // The asker's own hello sent back to it.
        SyncPeer asker3(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        QVERIFY(!asker3.acceptHello(asker3.hello()));

        // An old asker hello replayed to a giver: it answers, but the replayer cannot open a stream,
        // and the giver never sees the asker confirmed.
        SyncPeer asker4(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        const QByteArray recorded = asker4.hello();
        SyncPeer giver4(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(giver4.acceptHello(recorded));
        giver4.hello();
        SyncPeer giver5(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(giver5.acceptHello(recorded));
        giver5.hello();

        // A stream payload of the first session does not open in the second.
        SyncPeer real(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
        SyncPeer realGiver(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
        QVERIFY(handshake(real, realGiver));
        real.finish();
        const QByteArray streamed = real.next();
        QCOMPARE(giver5.consume(streamed), Status::Failed);
        QVERIFY(!giver5.confirmed());
    }

    void tamperTruncateReplayInTheStream() {
        auto session = [this](SyncPeer& a, SyncPeer& g) {
            QVERIFY(handshake(a, g));
            for (int i = 0; i < 3; ++i) QVERIFY(g.push(Kind::Item, randomBytes(100 * 1024)));
            g.finish();
        };

        // Tampered.
        {
            SyncPeer a(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            SyncPeer g(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
            session(a, g);
            QByteArray p = g.next();
            p[p.size() / 2] = static_cast<char>(p[p.size() / 2] ^ 1);
            QCOMPARE(a.consume(p), Status::Failed);
            QVERIFY(a.takeEntries().isEmpty());
        }

        // Replayed (the same payload twice) and reordered.
        {
            SyncPeer a(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            SyncPeer g(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
            session(a, g);
            const QByteArray p1 = g.next();
            const QByteArray p2 = g.next();
            QCOMPARE(a.consume(p1), Status::Open);
            QCOMPARE(a.consume(p1), Status::Failed);
            SyncPeer a2(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            SyncPeer g2(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
            session(a2, g2);
            const QByteArray q1 = g2.next();
            const QByteArray q2 = g2.next();
            const QByteArray q3 = g2.next();
            QCOMPARE(a2.consume(q1), Status::Open);
            QCOMPARE(a2.consume(q3), Status::Failed);
            Q_UNUSED(p2);
            Q_UNUSED(q2);
        }

        // Truncated: without the final payload the stream never ends.
        {
            SyncPeer a(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            SyncPeer g(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
            session(a, g);
            QList<QByteArray> payloads;
            while (g.hasPending()) payloads.append(g.next());
            payloads.removeLast();
            for (const QByteArray& p : payloads) QCOMPARE(a.consume(p), Status::Open);
            QVERIFY(!a.peerEnded());
            QVERIFY(g.sentEnd());
        }

        // The other direction's payload, and data after the end.
        {
            SyncPeer a(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            SyncPeer g(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
            session(a, g);
            a.finish();
            const QByteArray own = a.next();
            QCOMPARE(a.consume(own), Status::Failed);   // its own stream sent back to it

            SyncPeer a2(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            SyncPeer g2(sk_, 2, kGiver, kAsker, Role::Giver, giverHeads_);
            QVERIFY(handshake(a2, g2));
            g2.finish();
            const QByteArray last = g2.next();
            QCOMPARE(a2.consume(last), Status::Open);
            QVERIFY(a2.peerEnded());
            QCOMPARE(a2.consume(last), Status::Failed);
        }

        // Nothing streams before the handshake.
        {
            SyncPeer a(sk_, 2, kAsker, kGiver, Role::Asker, askerHeads_);
            QVERIFY(!a.push(Kind::Item, "x"));
            QVERIFY(a.next().isEmpty());
            QCOMPARE(a.consume(QByteArray(64, 'x')), Status::Failed);
        }
    }

    void refusesBadSetup() {
        SyncPeer same(sk_, 2, kAsker, kAsker, Role::Asker, {});
        QCOMPARE(same.status(), Status::Failed);
        QVERIFY(same.hello().isEmpty());
        SyncPeer shortKey(QByteArray(16, 'k'), 2, kAsker, kGiver, Role::Asker, {});
        QCOMPARE(shortKey.status(), Status::Failed);
        SyncPeer badId(sk_, 2, QStringLiteral("nope"), kGiver, Role::Asker, {});
        QCOMPARE(badId.status(), Status::Failed);
    }
};

QTEST_MAIN(TestSyncPeer)
#include "tst_syncpeer.moc"
