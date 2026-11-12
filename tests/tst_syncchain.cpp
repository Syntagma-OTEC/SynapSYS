/**
 * @file tst_syncchain.cpp
 * @brief Per-device chains of the sync log: in order, duplicates, gaps and their closing, withheld
 *        tails via heads, snapshot heads, and the state file.
 */

#include <QtTest>
#include <sodium.h>

#include "src/network/SyncChain.h"

using namespace synapsys::network;
using Result = SyncChain::Result;
using Range = SyncChain::Range;

namespace {
    const QString kDevA = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kDevB = QStringLiteral("fedcba9876543210fedcba9876543210");

    /** @brief One device's entries 1..count, each linked to the one before. */
    struct Written {
        QList<SyncEntry> entries;
        QList<QByteArray> plains;
    };

    Written write(const QString& device, int count, int salt = 0) {
        Written w;
        HlcClock clock(device);
        SyncEntry::Head head;
        for (int i = 0; i < count; ++i) {
            const SyncEntry e = SyncEntry::next(head, device, clock.tick(1000 + i),
                                                SyncEntry::item(SyncKeys::fav(QString::number(i)), i + salt));
            const QByteArray plain = e.serialize();
            w.entries.append(e);
            w.plains.append(plain);
            head = { e.counter, SyncEntry::hash(plain) };
        }
        return w;
    }

    Result feed(SyncChain& chain, const Written& w, int counter) {
        return chain.apply(w.entries.at(counter - 1), w.plains.at(counter - 1));
    }

    SyncEntry::Head headOf(const Written& w, int counter) {
        return { static_cast<quint64>(counter), SyncEntry::hash(w.plains.at(counter - 1)) };
    }
}

class TestSyncChain : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
    }

    void inOrderAndDuplicates() {
        const Written a = write(kDevA, 5);
        SyncChain chain;
        for (int c = 1; c <= 5; ++c) QCOMPARE(feed(chain, a, c), Result::Applied);
        QCOMPARE(chain.head(kDevA), headOf(a, 5));
        QVERIFY(!chain.hasGaps());

        // Read again: duplicates, whatever their order.
        QCOMPARE(feed(chain, a, 3), Result::Duplicate);
        QCOMPARE(feed(chain, a, 5), Result::Duplicate);
        QCOMPARE(chain.heads().size(), 1);
    }

    void brokenLinksAreRejected() {
        const Written a = write(kDevA, 3);
        const Written other = write(kDevA, 3, 100);   // another history of the same device
        SyncChain chain;
        QCOMPARE(feed(chain, a, 1), Result::Applied);
        QCOMPARE(feed(chain, other, 2), Result::Rejected);   // p is not entry 1's hash
        QCOMPARE(chain.head(kDevA).c, 1ull);

        // c = 1 must link to 32 zero bytes.
        QCOMPARE(chain.apply(kDevB, 1, QByteArray(32, 'x'), QByteArray(32, 'h')), Result::Rejected);
        QCOMPARE(chain.apply(QStringLiteral("nope"), 1, QByteArray(32, '\0'), QByteArray(32, 'h')), Result::Rejected);
        QCOMPARE(chain.apply(kDevB, 0, QByteArray(32, '\0'), QByteArray(32, 'h')), Result::Rejected);
    }

    void gapOpensAndCloses() {
        const Written a = write(kDevA, 6);
        SyncChain chain;
        QCOMPARE(feed(chain, a, 1), Result::Applied);
        QCOMPARE(feed(chain, a, 2), Result::Applied);

        // 5 before 3 and 4: a gap of two.
        QCOMPARE(feed(chain, a, 5), Result::Gap);
        QVERIFY(chain.hasGaps());
        QCOMPARE(chain.missing(kDevA), (QList<Range>{ { 3, 4 } }));
        QCOMPARE(feed(chain, a, 5), Result::Duplicate);   // kept in its run

        // 6 joins the run; 4 joins it from below; 3 closes the hole and the head jumps to 6.
        QCOMPARE(feed(chain, a, 6), Result::Gap);
        QCOMPARE(feed(chain, a, 4), Result::Gap);
        QCOMPARE(chain.missing(kDevA), (QList<Range>{ { 3, 3 } }));
        QCOMPARE(feed(chain, a, 3), Result::Applied);
        QVERIFY(!chain.hasGaps());
        QCOMPARE(chain.head(kDevA), headOf(a, 6));
    }

    void severalHolesAndBadNeighbours() {
        const Written a = write(kDevA, 9);
        const Written other = write(kDevA, 9, 100);
        SyncChain chain;
        QCOMPARE(feed(chain, a, 3), Result::Gap);
        QCOMPARE(feed(chain, a, 6), Result::Gap);
        QCOMPARE(feed(chain, a, 9), Result::Gap);
        QCOMPARE(chain.missing(kDevA), (QList<Range>{ { 1, 2 }, { 4, 5 }, { 7, 8 } }));

        // Next to a run, it must link to it on that side.
        QCOMPARE(feed(chain, other, 4), Result::Rejected);
        QCOMPARE(feed(chain, other, 8), Result::Rejected);
        QCOMPARE(feed(chain, a, 4), Result::Gap);
        QCOMPARE(feed(chain, a, 5), Result::Gap);      // joins 3..4 with 6
        QCOMPARE(chain.missing(kDevA), (QList<Range>{ { 1, 2 }, { 7, 8 } }));

        // Out of order all the way down.
        QCOMPARE(feed(chain, a, 2), Result::Gap);
        QCOMPARE(feed(chain, a, 1), Result::Applied);
        QCOMPARE(chain.head(kDevA).c, 6ull);
        QCOMPARE(feed(chain, a, 8), Result::Gap);
        QCOMPARE(feed(chain, a, 7), Result::Applied);
        QCOMPARE(chain.head(kDevA), headOf(a, 9));
        QVERIFY(!chain.hasGaps());
    }

    void withheldTailViaHeads() {
        const Written a = write(kDevA, 5);
        SyncChain chain;
        for (int c = 1; c <= 3; ++c) feed(chain, a, c);
        QVERIFY(!chain.hasGaps());

        // The device says it is at 5: the server withheld 4 and 5.
        QVERIFY(chain.learnHead(kDevA, headOf(a, 5)));
        QVERIFY(chain.hasGaps());
        QCOMPARE(chain.gaps().value(kDevA), (QList<Range>{ { 4, 5 } }));
        QVERIFY(!chain.learnHead(kDevA, headOf(a, 4)));   // behind what was heard: no change
        QVERIFY(!chain.learnHead(kDevA, headOf(a, 2)));

        QCOMPARE(feed(chain, a, 4), Result::Applied);
        QCOMPARE(chain.missing(kDevA), (QList<Range>{ { 5, 5 } }));
        QCOMPARE(feed(chain, a, 5), Result::Applied);
        QVERIFY(!chain.hasGaps());
        QVERIFY(!chain.forked(kDevA));

        // A device never read that says it has entries: all of them are missing.
        QVERIFY(chain.learnHead(kDevB, { 3, QByteArray(32, 'h') }));
        QCOMPARE(chain.missing(kDevB), (QList<Range>{ { 1, 3 } }));
        QVERIFY(!chain.learnHead(kDevB, { 0, QByteArray() }));   // malformed: ignored
    }

    void headsThatDisagreeMarkAFork() {
        const Written a = write(kDevA, 3);
        SyncChain chain;
        for (int c = 1; c <= 3; ++c) feed(chain, a, c);
        QVERIFY(!chain.learnHead(kDevA, { 3, QByteArray(32, 'x') }));
        QVERIFY(chain.forked(kDevA));

        // Heard ahead, then the entry there turns out to be another one.
        const Written b = write(kDevB, 2);
        SyncChain other;
        feed(other, b, 1);
        other.learnHead(kDevB, { 2, QByteArray(32, 'y') });
        QCOMPARE(feed(other, b, 2), Result::Applied);
        QVERIFY(other.forked(kDevB));
        QVERIFY(!other.hasGaps());
    }

    void snapshotHeadsCoverGaps() {
        const Written a = write(kDevA, 8);
        const Written b = write(kDevB, 3);
        SyncChain chain;
        feed(chain, a, 1);
        QCOMPARE(feed(chain, a, 4), Result::Gap);
        QCOMPARE(feed(chain, a, 7), Result::Gap);
        chain.learnHead(kDevB, headOf(b, 3));
        QCOMPARE(chain.gaps().size(), 2);

        // A snapshot folded up to A's 5 and B's 3: below them nothing is missing; 7 still waits for 6.
        const QMap<QString, SyncEntry::Head> snap{ { kDevA, headOf(a, 5) }, { kDevB, headOf(b, 3) } };
        QVERIFY(chain.adoptSnapshotHeads(snap));
        QCOMPARE(chain.head(kDevA), headOf(a, 5));
        QCOMPARE(chain.missing(kDevA), (QList<Range>{ { 6, 6 } }));
        QVERIFY(chain.missing(kDevB).isEmpty());
        QCOMPARE(chain.head(kDevB), headOf(b, 3));

        // Never back down; the next entry continues from the snapshot head.
        QVERIFY(!chain.adoptSnapshotHeads({ { kDevA, headOf(a, 2) } }));
        QCOMPARE(feed(chain, a, 6), Result::Applied);
        QCOMPARE(chain.head(kDevA), headOf(a, 7));
        QCOMPARE(feed(chain, a, 8), Result::Applied);
        QVERIFY(!chain.hasGaps());

        // A run straddling a snapshot head: the snapshot vouches below it.
        SyncChain straddle;
        feed(straddle, a, 3);
        feed(straddle, a, 4);
        QVERIFY(straddle.adoptSnapshotHeads({ { kDevA, headOf(a, 3) } }));
        QCOMPARE(straddle.head(kDevA), headOf(a, 4));
        QVERIFY(!straddle.hasGaps());
    }

    void foldHeadsStopAtTheFirstHole() {
        // A fold read A's 1..3 and 6..7 (4..5 withheld): its own chain gives head 3 and the run 6..7,
        // never head 7. A reader that adopts both keeps 4..5 open and links 8 to the run.
        const Written a = write(kDevA, 8);
        SyncChain fold;
        for (int c : { 1, 2, 3, 6, 7 }) feed(fold, a, c);
        QCOMPARE(fold.head(kDevA), headOf(a, 3));
        const QList<SyncChain::Run> runs = fold.runs(kDevA);
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs.first().from, 6ull);
        QCOMPARE(runs.first().to, 7ull);
        QCOMPARE(runs.first().lastHash, headOf(a, 7).hash);
        QVERIFY(fold.devices().contains(kDevA));

        SyncChain reader;
        QVERIFY(reader.adoptSnapshot(fold.heads(), { { kDevA, runs } }));
        QCOMPARE(reader.missing(kDevA), (QList<Range>{ { 4, 5 } }));
        QCOMPARE(feed(reader, a, 8), Result::Gap);
        QCOMPARE(reader.missing(kDevA), (QList<Range>{ { 4, 5 } }));
        QCOMPARE(feed(reader, a, 4), Result::Applied);
        QCOMPARE(feed(reader, a, 5), Result::Applied);
        QCOMPARE(reader.head(kDevA), headOf(a, 8));
        QVERIFY(!reader.hasGaps());

        // A run the reader holds already adds nothing; nor does one below its head.
        SyncChain held;
        feed(held, a, 6);
        held.adoptSnapshot({}, { { kDevA, runs } });
        QCOMPARE(held.runs(kDevA).size(), 1);

        // Only a switch-off record's heads close holes, and only up to them: 4..5 below 5 close, a later hole stays.
        SyncChain off;
        for (int c : { 1, 2, 3, 6 }) feed(off, a, c);
        QCOMPARE(feed(off, a, 8), Result::Gap);
        QVERIFY(off.adoptSnapshotHeads({ { kDevA, headOf(a, 5) } }));
        QCOMPARE(off.missing(kDevA), (QList<Range>{ { 7, 7 } }));
    }

    void aheadOfAPeer() {
        const Written a = write(kDevA, 5);
        const Written b = write(kDevB, 2);
        SyncChain chain;
        for (int c = 1; c <= 5; ++c) feed(chain, a, c);
        feed(chain, b, 1);
        feed(chain, b, 2);

        const QMap<QString, SyncChain::Range> lacks = chain.aheadOf({ { kDevA, headOf(a, 3) } });
        QCOMPARE(lacks.size(), 2);
        QCOMPARE(lacks.value(kDevA), (Range{ 4, 5 }));
        QCOMPARE(lacks.value(kDevB), (Range{ 1, 2 }));
        QVERIFY(chain.aheadOf(chain.heads()).isEmpty());
    }

    void stateFileRoundTrip() {
        const Written a = write(kDevA, 7);
        const Written b = write(kDevB, 2);
        SyncChain chain;
        feed(chain, a, 1);
        feed(chain, a, 3);
        feed(chain, a, 4);
        feed(chain, a, 6);
        feed(chain, b, 1);
        chain.learnHead(kDevB, headOf(b, 2));
        chain.learnHead(kDevA, { 9, QByteArray(32, 'z') });

        const std::optional<SyncChain> back = SyncChain::fromJson(chain.toJson());
        QVERIFY(back);
        QCOMPARE(back->toJson(), chain.toJson());
        QCOMPARE(back->gaps(), chain.gaps());
        QCOMPARE(back->missing(kDevA), (QList<Range>{ { 2, 2 }, { 5, 5 }, { 7, 9 } }));

        // It goes on where it stood: runs still check their links.
        SyncChain restored = *back;
        QCOMPARE(feed(restored, a, 2), Result::Applied);
        QCOMPARE(restored.head(kDevA).c, 4ull);
        QCOMPARE(feed(restored, b, 2), Result::Applied);
        QVERIFY(restored.missing(kDevB).isEmpty());

        // Strict: overlapping runs, a bad hash, another version.
        QJsonObject bad = chain.toJson();
        QJsonObject devices = bad["devices"].toObject();
        QJsonObject da = devices[kDevA].toObject();
        da["r"] = QJsonArray{ QJsonArray{ 3, 4, da["r"].toArray().at(0).toArray().at(2), da["r"].toArray().at(0).toArray().at(3) },
                              QJsonArray{ 4, 6, da["r"].toArray().at(0).toArray().at(2), da["r"].toArray().at(0).toArray().at(3) } };
        devices[kDevA] = da;
        bad["devices"] = devices;
        QVERIFY(!SyncChain::fromJson(bad));
        bad = chain.toJson();
        devices = bad["devices"].toObject();
        da = devices[kDevA].toObject();
        da["h"] = QStringLiteral("AAAA");
        devices[kDevA] = da;
        bad["devices"] = devices;
        QVERIFY(!SyncChain::fromJson(bad));
        bad = chain.toJson();
        bad["v"] = 2;
        QVERIFY(!SyncChain::fromJson(bad));
        QVERIFY(SyncChain::fromJson(SyncChain().toJson()));
    }

    void forgetDropsADevice() {
        SyncChain chain;
        chain.learnHead(kDevB, { 3, QByteArray(32, 'h') });
        QVERIFY(chain.hasGaps());
        chain.forget(kDevB);
        QVERIFY(!chain.hasGaps());
    }
};

QTEST_MAIN(TestSyncChain)
#include "tst_syncchain.moc"
