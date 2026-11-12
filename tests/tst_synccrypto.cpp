/**
 * @file tst_synccrypto.cpp
 * @brief Sync log keys, seal/open with its associated data, tags and the padding buckets.
 */

#include <QtTest>
#include <sodium.h>

#include "src/network/SyncCrypto.h"

using synapsys::network::SyncCrypto;
using Kind = SyncCrypto::Kind;

namespace {
    QByteArray randomBytes(int n) {
        QByteArray k(n, '\0');
        randombytes_buf(k.data(), static_cast<size_t>(n));
        return k;
    }

    const QString kDevA = QString(32, QLatin1Char('a'));
    const QString kDevB = QString(32, QLatin1Char('b'));
}

class TestSyncCrypto : public QObject {
    Q_OBJECT

    QByteArray sk_;
    SyncCrypto::Envelope env_;

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
    }

    void init() {
        sk_ = randomBytes(32);
        env_ = {};
        env_.serverKey = randomBytes(32);
        env_.userId = QStringLiteral("42");
        env_.skv = 3;
        env_.tag = SyncCrypto::tag(SyncCrypto::tagKey(sk_), QStringLiteral("read:dm:7"));
        env_.kind = Kind::Item;
    }

    void keysAreSeparateAndStable() {
        const QByteArray seal = SyncCrypto::sealKey(sk_);
        const QByteArray tag = SyncCrypto::tagKey(sk_);
        QCOMPARE(seal.size(), 32);
        QCOMPARE(tag.size(), 32);
        QVERIFY(seal != tag && seal != sk_);
        QCOMPARE(SyncCrypto::sealKey(sk_), seal);
        QVERIFY(SyncCrypto::sealKey(randomBytes(32)) != seal);
        QVERIFY(SyncCrypto::sealKey(QByteArray(31, 'x')).isEmpty());
        QVERIFY(SyncCrypto::tagKey({}).isEmpty());
    }

    void peerKeysIgnoreOrderButNotNonces() {
        const QByteArray na = randomBytes(24), nb = randomBytes(24);
        const QByteArray k = SyncCrypto::peerKey(sk_, kDevA, na, kDevB, nb);
        QCOMPARE(k.size(), 32);
        QCOMPARE(SyncCrypto::peerKey(sk_, kDevB, nb, kDevA, na), k);   // either side, the same key
        QVERIFY(SyncCrypto::peerKey(sk_, kDevA, nb, kDevB, na) != k);  // nonces swapped between devices
        QVERIFY(SyncCrypto::peerKey(sk_, kDevA, na, kDevB, randomBytes(24)) != k);
        QVERIFY(SyncCrypto::peerKey(randomBytes(32), kDevA, na, kDevB, nb) != k);
        QVERIFY(SyncCrypto::peerKey(sk_, kDevA, na, kDevA, nb).isEmpty());

        const QByteArray auth = SyncCrypto::peerAuthKey(sk_, kDevA, kDevB);
        QCOMPARE(SyncCrypto::peerAuthKey(sk_, kDevB, kDevA), auth);
        QVERIFY(auth != k);
        QVERIFY(SyncCrypto::peerAuthKey(sk_, kDevA, QString(32, QLatin1Char('c'))) != auth);
    }

    void tagsAreKeyedAndPerItem() {
        const QByteArray tk = SyncCrypto::tagKey(sk_);
        const QByteArray t1 = SyncCrypto::tag(tk, QStringLiteral("msg:42:abc"));
        QCOMPARE(t1.size(), 32);
        QCOMPARE(SyncCrypto::tag(tk, QStringLiteral("msg:42:abc")), t1);
        QVERIFY(SyncCrypto::tag(tk, QStringLiteral("msg:42:abd")) != t1);
        QVERIFY(SyncCrypto::tag(SyncCrypto::tagKey(randomBytes(32)), QStringLiteral("msg:42:abc")) != t1);
        QVERIFY(SyncCrypto::tag(tk, QString()).isEmpty());
        QVERIFY(SyncCrypto::tag(QByteArray(5, 'x'), QStringLiteral("x")).isEmpty());
    }

    void roundTrip() {
        const QByteArray plain = R"({"d":"x","v":null})";
        const QByteArray blob = SyncCrypto::seal(sk_, env_, plain);
        QCOMPARE(blob.size(), 256 + 40);
        const std::optional<QByteArray> opened = SyncCrypto::open(sk_, env_, blob);
        QVERIFY(opened);
        QCOMPARE(*opened, plain);

        // A fresh nonce every time.
        QVERIFY(SyncCrypto::seal(sk_, env_, plain) != blob);

        // The empty plaintext pads too.
        const QByteArray empty = SyncCrypto::seal(sk_, env_, QByteArray());
        QCOMPARE(empty.size(), 296);
        QCOMPARE(*SyncCrypto::open(sk_, env_, empty), QByteArray());
    }

    void wrongKeyOrAnyBoundFieldFails() {
        const QByteArray blob = SyncCrypto::seal(sk_, env_, QByteArrayLiteral("payload"));
        QVERIFY(SyncCrypto::open(sk_, env_, blob));
        QVERIFY(!SyncCrypto::open(randomBytes(32), env_, blob));

        auto changed = [&](auto mutate) {
            SyncCrypto::Envelope e = env_;
            mutate(e);
            return SyncCrypto::open(sk_, e, blob).has_value();
        };
        QVERIFY(!changed([](SyncCrypto::Envelope& e) { e.serverKey[0] = static_cast<char>(e.serverKey[0] ^ 1); }));
        QVERIFY(!changed([](SyncCrypto::Envelope& e) { e.userId = QStringLiteral("43"); }));
        QVERIFY(!changed([](SyncCrypto::Envelope& e) { e.skv = 4; }));
        QVERIFY(!changed([](SyncCrypto::Envelope& e) { e.tag[31] = static_cast<char>(e.tag[31] ^ 1); }));
        QVERIFY(!changed([](SyncCrypto::Envelope& e) { e.kind = Kind::Message; }));

        // Changed bytes anywhere, a cut or a longer blob.
        for (int at : { 0, 23, 24, 100, static_cast<int>(blob.size()) - 1 }) {
            QByteArray bad = blob;
            bad[at] = static_cast<char>(bad[at] ^ 0x40);
            QVERIFY(!SyncCrypto::open(sk_, env_, bad));
        }
        QVERIFY(!SyncCrypto::open(sk_, env_, blob.left(blob.size() - 1)));
        QVERIFY(!SyncCrypto::open(sk_, env_, blob + QByteArray(1024 - 256, '\0')));
    }

    void refusesBadInput() {
        SyncCrypto::Envelope e = env_;
        e.tag = QByteArray(31, 'x');
        QVERIFY(SyncCrypto::seal(sk_, e, "x").isEmpty());
        e = env_;
        e.kind = static_cast<Kind>(9);
        QVERIFY(SyncCrypto::seal(sk_, e, "x").isEmpty());
        QVERIFY(SyncCrypto::seal(QByteArray(16, 'k'), env_, "x").isEmpty());
        QVERIFY(SyncCrypto::seal(sk_, env_, QByteArray(SyncCrypto::kMaxPlainBytes + 1, 'x')).isEmpty());
        QVERIFY(!SyncCrypto::isKind(0));
        QVERIFY(SyncCrypto::isKind(4));
        QVERIFY(!SyncCrypto::isKind(5));
    }

    void bucketEdges() {
        // Every bucket: B - 1 fits, B goes to the next one.
        int previous = 0;
        for (int bucket : SyncCrypto::kBuckets) {
            QCOMPARE(SyncCrypto::bucketFor(previous), bucket);          // just above the last bucket
            QCOMPARE(SyncCrypto::bucketFor(bucket - 1), bucket);
            QCOMPARE(SyncCrypto::sealedSize(bucket - 1), qint64(bucket) + 40);
            QVERIFY(SyncCrypto::isSealedSize(qint64(bucket) + 40));
            QVERIFY(!SyncCrypto::isSealedSize(qint64(bucket) + 39));
            QVERIFY(!SyncCrypto::isSealedSize(qint64(bucket) + 41));
            QVERIFY(!SyncCrypto::isSealedSize(bucket));
            previous = bucket;
        }
        QCOMPARE(SyncCrypto::bucketFor(0), 256);
        QCOMPARE(SyncCrypto::bucketFor(256), 1024);
        QCOMPARE(SyncCrypto::bucketFor(SyncCrypto::kMaxPlainBytes), 1024 * 1024);
        QCOMPARE(SyncCrypto::bucketFor(SyncCrypto::kMaxPlainBytes + 1), 0);
        QCOMPARE(SyncCrypto::bucketFor(-1), 0);
        QCOMPARE(SyncCrypto::sealedSize(SyncCrypto::kMaxPlainBytes + 1), qint64(0));
    }

    void sealsAtEveryBucketEdge() {
        for (int bucket : SyncCrypto::kBuckets) {
            for (int size : { bucket - 1, bucket }) {
                if (size > SyncCrypto::kMaxPlainBytes) continue;
                const QByteArray plain = randomBytes(size);
                const QByteArray blob = SyncCrypto::seal(sk_, env_, plain);
                QCOMPARE(qint64(blob.size()), SyncCrypto::sealedSize(size));
                QVERIFY(SyncCrypto::isSealedSize(blob.size()));
                const std::optional<QByteArray> opened = SyncCrypto::open(sk_, env_, blob);
                QVERIFY(opened);
                QCOMPARE(*opened, plain);
            }
        }
    }

    void associatedDataIsFramed() {
        // A user id cannot borrow bytes from the server key: framing keeps the fields apart.
        SyncCrypto::Envelope a = env_, b = env_;
        a.serverKey = "ab";
        a.userId = "c";
        b.serverKey = "a";
        b.userId = "bc";
        QVERIFY(SyncCrypto::associatedData(a) != SyncCrypto::associatedData(b));
        QVERIFY(SyncCrypto::associatedData(env_).startsWith("SynapSYS/sync/entry/v1"));
    }
};

QTEST_MAIN(TestSyncCrypto)
#include "tst_synccrypto.moc"
