#include <QBuffer>
#include <QRandomGenerator>
#include <QTemporaryFile>
#include <QtTest>

#include <sodium.h>

#include "src/crypto/FileCrypto.h"

using synapsys::crypto::FileCrypto;
using synapsys::crypto::SealedFileReader;

class TestFileCrypto : public QObject {
    Q_OBJECT

    static QByteArray randomBytes(qint64 n) {
        QByteArray out(n, Qt::Uninitialized);
        if (n > 0) randombytes_buf(out.data(), static_cast<size_t>(n));
        return out;
    }

    static QByteArray sealBytes(const QByteArray& plain, const QByteArray& key) {
        QBuffer in;
        in.setData(plain);
        in.open(QIODevice::ReadOnly);

        QBuffer out;
        out.open(QIODevice::WriteOnly);

        if (!FileCrypto::seal(in, plain.size(), out, key)) return {};
        return out.data();
    }

    static bool openBytes(const QByteArray& blob, const QByteArray& key, QByteArray* plain) {
        QBuffer in;
        in.setData(blob);
        in.open(QIODevice::ReadOnly);

        QBuffer out;
        out.open(QIODevice::WriteOnly);

        const bool ok = FileCrypto::open(in, out, key);
        *plain = out.data();
        return ok;
    }

    static QString writeTemp(QTemporaryFile& f, const QByteArray& bytes) {
        if (!f.open()) return {};
        f.write(bytes);
        f.close();
        return f.fileName();
    }

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    void sizesAreExactBothWays_data() {
        QTest::addColumn<qint64>("size");
        for (qint64 n : { qint64(0), qint64(1), qint64(FileCrypto::kSegmentBytes - 1), qint64(FileCrypto::kSegmentBytes),
                          qint64(FileCrypto::kSegmentBytes + 1), qint64(5) * FileCrypto::kSegmentBytes + 17,
                          qint64(4096) * 1024 * 1024 })
            QTest::addRow("%lld", static_cast<long long>(n)) << n;
    }

    void sizesAreExactBothWays() {
        QFETCH(qint64, size);
        QCOMPARE(FileCrypto::plainSize(FileCrypto::sealedSize(size)), size);
    }

    void onlySizesSealCanMakeAreAccepted() {
        QCOMPARE(FileCrypto::plainSize(0), qint64(-1));
        QCOMPARE(FileCrypto::plainSize(FileCrypto::kPrefixBytes + FileCrypto::kTagBytes - 1), qint64(-1));

        // A full segment and then an empty one: seal() never ends like that.
        const qint64 fullThenEmpty = FileCrypto::kPrefixBytes + FileCrypto::kSegmentBytes + 2 * FileCrypto::kTagBytes;
        QCOMPARE(FileCrypto::plainSize(fullThenEmpty), qint64(-1));
    }

    void filesRoundTrip_data() {
        QTest::addColumn<int>("size");
        for (int n : { 0, 1, 1000, FileCrypto::kSegmentBytes, FileCrypto::kSegmentBytes + 1, 3 * FileCrypto::kSegmentBytes + 5 })
            QTest::addRow("%d", n) << n;
    }

    void filesRoundTrip() {
        QFETCH(int, size);

        const QByteArray key = FileCrypto::newKey();
        const QByteArray plain = randomBytes(size);
        const QByteArray blob = sealBytes(plain, key);
        QCOMPARE(blob.size(), FileCrypto::sealedSize(size));

        QByteArray back;
        QVERIFY(openBytes(blob, key, &back));
        QCOMPARE(back, plain);
    }

    void theSameFileSealsDifferentlyEveryTime() {
        const QByteArray key = FileCrypto::newKey();
        const QByteArray plain = randomBytes(100);
        QVERIFY(sealBytes(plain, key) != sealBytes(plain, key));
    }

    void aWrongKeyOrAnAlteredBlobDoesNotOpen() {
        const QByteArray key = FileCrypto::newKey();
        const QByteArray blob = sealBytes(randomBytes(2 * FileCrypto::kSegmentBytes + 10), key);
        QByteArray back;
        QVERIFY(!openBytes(blob, FileCrypto::newKey(), &back));

        for (qint64 at : { qint64(0), qint64(FileCrypto::kPrefixBytes), qint64(FileCrypto::kPrefixBytes + FileCrypto::kSegmentBytes + 20),
                           blob.size() - 1 }) {
            QByteArray altered = blob;
            altered[at] = static_cast<char>(altered[at] ^ 0x01);
            QVERIFY2(!openBytes(altered, key, &back), qPrintable(QStringLiteral("flipped byte %1").arg(at)));
        }
    }

    void aBlobCutAtASegmentEdgeIsNotAShorterFile() {
        const QByteArray key = FileCrypto::newKey();
        const QByteArray blob = sealBytes(randomBytes(3 * FileCrypto::kSegmentBytes), key);
        const QByteArray twoSegments = blob.left(FileCrypto::kPrefixBytes + 2 * (FileCrypto::kSegmentBytes + FileCrypto::kTagBytes));
        QCOMPARE(FileCrypto::plainSize(twoSegments.size()), qint64(2) * FileCrypto::kSegmentBytes);

        QByteArray back;
        QVERIFY(!openBytes(twoSegments, key, &back));
    }

    void segmentsCannotBeSwapped() {
        const QByteArray key = FileCrypto::newKey();
        const QByteArray blob = sealBytes(randomBytes(3 * FileCrypto::kSegmentBytes), key);
        const int seg = FileCrypto::kSegmentBytes + FileCrypto::kTagBytes;

        QByteArray swapped = blob.left(FileCrypto::kPrefixBytes);
        swapped += blob.mid(FileCrypto::kPrefixBytes + seg, seg);
        swapped += blob.mid(FileCrypto::kPrefixBytes, seg);
        swapped += blob.mid(FileCrypto::kPrefixBytes + 2 * seg);
        QCOMPARE(swapped.size(), blob.size());

        QByteArray back;
        QVERIFY(!openBytes(swapped, key, &back));
    }

    void theReaderReadsAnywhere() {
        const QByteArray key = FileCrypto::newKey();
        const QByteArray plain = randomBytes(4 * FileCrypto::kSegmentBytes + 1234);

        QTemporaryFile tmp;
        SealedFileReader reader(writeTemp(tmp, sealBytes(plain, key)), key);
        QVERIFY(reader.open(QIODevice::ReadOnly));
        QCOMPARE(reader.size(), plain.size());
        QVERIFY(!reader.isSequential());

        // Across segment edges, backwards and forwards, the way a player seeks.
        auto* rng = QRandomGenerator::global();
        for (int i = 0; i < 200; ++i) {
            const qint64 at = rng->bounded(plain.size());
            const qint64 n = std::min<qint64>(rng->bounded(3 * FileCrypto::kSegmentBytes) + 1, plain.size() - at);
            QVERIFY(reader.seek(at));
            QCOMPARE(reader.read(n), plain.mid(at, n));
        }

        QVERIFY(reader.seek(0));
        QCOMPARE(reader.readAll(), plain);
        QVERIFY(reader.atEnd());
        QVERIFY(!reader.seek(plain.size() + 1));
    }

    void theReaderRefusesWhatDoesNotOpen() {
        const QByteArray key = FileCrypto::newKey();
        const QByteArray blob = sealBytes(randomBytes(3 * FileCrypto::kSegmentBytes + 9), key);

        QTemporaryFile wrongKey;
        QVERIFY(!SealedFileReader(writeTemp(wrongKey, blob), FileCrypto::newKey()).open(QIODevice::ReadOnly));

        QTemporaryFile cut;
        QVERIFY(!SealedFileReader(writeTemp(cut, blob.left(blob.size() - 9)), key).open(QIODevice::ReadOnly));

        // Damage in the middle is found when it is read, and nothing of that segment comes out.
        QByteArray altered = blob;
        altered[FileCrypto::kPrefixBytes + FileCrypto::kSegmentBytes + FileCrypto::kTagBytes + 5] ^= 0x40;

        QTemporaryFile damaged;
        SealedFileReader reader(writeTemp(damaged, altered), key);
        QVERIFY(reader.open(QIODevice::ReadOnly));
        QCOMPARE(reader.read(FileCrypto::kSegmentBytes).size(), qint64(FileCrypto::kSegmentBytes));
        QCOMPARE(reader.read(10), QByteArray());
        QVERIFY(reader.seek(FileCrypto::kSegmentBytes + 1));
        QCOMPARE(reader.read(1), QByteArray());

        // Never for writing.
        QTemporaryFile any;
        QVERIFY(!SealedFileReader(writeTemp(any, blob), key).open(QIODevice::ReadWrite));
    }
};

QTEST_GUILESS_MAIN(TestFileCrypto)
#include "tst_filecrypto.moc"
