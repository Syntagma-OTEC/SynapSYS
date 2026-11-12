/**
 * @file tst_syncsnapshot.cpp
 * @brief Compaction snapshots: fold into padded pages with the heads on page 0, unfold, and drop the
 *        oldest messages under a byte budget.
 */

#include <QtTest>
#include <sodium.h>

#include "src/network/SyncChain.h"
#include "src/network/SyncSnapshot.h"

using namespace synapsys::network;
using State = SyncSnapshot::State;
using Record = SyncSnapshot::Record;

namespace {
    const QString kDevA = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kDevB = QStringLiteral("fedcba9876543210fedcba9876543210");

    Record rec(qint64 ms, const QJsonValue& v, const QString& d = kDevA) {
        Record r;
        r.t.ms = ms;
        r.t.n = 0;
        r.t.d = d;
        r.value = v;
        return r;
    }

    State sample() {
        State s;
        s.fromSeq = 1;
        s.uptoSeq = 900;
        s.heads.insert(kDevA, { 40, QByteArray(32, 'a') });
        s.heads.insert(kDevB, { 7, QByteArray(32, 'b') });
        SyncSnapshot::put(s, SyncKeys::fav("1"), rec(10, true));
        SyncSnapshot::put(s, SyncKeys::read("dm", "7"), rec(11, QJsonObject{ { "last", "m3" } }));
        SyncSnapshot::put(s, SyncKeys::note("42"), rec(12, QJsonValue::Null));   // a deletion stays
        SyncSnapshot::put(s, SyncKeys::msg("42", "m1"), rec(20, QJsonObject{ { "body", "hello" }, { "own", true } }));
        SyncSnapshot::put(s, SyncKeys::edit("42", "m1"), rec(25, QJsonObject{ { "body", "hello!" } }));
        return s;
    }

    /** @brief A state with @p count messages of about @p bodyBytes each, oldest first. */
    State bulky(int count, int bodyBytes) {
        State s;
        s.heads.insert(kDevA, { static_cast<quint64>(count), QByteArray(32, 'a') });
        SyncSnapshot::put(s, SyncKeys::fav("9"), rec(1, true));
        const QString body(bodyBytes, QLatin1Char('x'));
        for (int i = 0; i < count; ++i)
            SyncSnapshot::put(s, SyncKeys::msg("42", QStringLiteral("m%1").arg(i, 6, 10, QLatin1Char('0'))),
                              rec(1000 + i, QJsonObject{ { "body", body } }));
        return s;
    }
}

class TestSyncSnapshot : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
    }

    void putIsLastWriterWins() {
        State s;
        QVERIFY(SyncSnapshot::put(s, "fav:1", rec(10, 1)));
        QVERIFY(!SyncSnapshot::put(s, "fav:1", rec(9, 2)));
        QVERIFY(!SyncSnapshot::put(s, "fav:1", rec(10, 3)));             // the same clock does not win again
        QVERIFY(SyncSnapshot::put(s, "fav:1", rec(10, 4, kDevB)));      // tie broken by device
        QCOMPARE(s.records.value("fav:1").value.toInt(), 4);
        QVERIFY(!SyncSnapshot::put(s, "ackeys:1", rec(11, 1)));
    }

    void foldUnfoldRoundTrip() {
        const State s = sample();
        QString error;
        const std::optional<QList<QByteArray>> pages = SyncSnapshot::fold(s, &error);
        QVERIFY2(pages, qPrintable(error));
        QCOMPARE(pages->size(), 1);
        QVERIFY(pages->first().size() <= SyncCrypto::kMaxPlainBytes);
        QCOMPARE(SyncSnapshot::sealedBytes(*pages), qint64(SyncCrypto::sealedSize(pages->first().size())));

        const std::optional<State> back = SyncSnapshot::unfold(*pages, &error);
        QVERIFY2(back, qPrintable(error));
        QCOMPARE(back->fromSeq, 1ull);
        QCOMPARE(back->uptoSeq, 900ull);
        QCOMPARE(back->heads, s.heads);
        QCOMPARE(back->records.keys(), s.records.keys());
        for (auto it = s.records.constBegin(); it != s.records.constEnd(); ++it) {
            QVERIFY(back->records.value(it.key()).t == it->t);
            QCOMPARE(back->records.value(it.key()).value, it->value);
        }
        QVERIFY(back->records.value(SyncKeys::note("42")).value.isNull());

        // Page 0's heads take a chain on from there.
        SyncChain chain;
        QVERIFY(chain.adoptSnapshotHeads(back->heads));
        QCOMPARE(chain.head(kDevA).c, 40ull);
        QCOMPARE(chain.head(kDevB).c, 7ull);

        // An empty state still has page 0 (heads and range).
        State empty;
        empty.heads.insert(kDevA, { 1, QByteArray(32, 'a') });
        const auto one = SyncSnapshot::fold(empty);
        QVERIFY(one && one->size() == 1);
        QCOMPARE(SyncSnapshot::unfold(*one)->heads, empty.heads);
    }

    void manyPagesEachUnderTheBucket() {
        // ~9 MiB of messages: three or more pages, each a whole 1 MiB bucket at most.
        const State s = bulky(9 * 1024, 1000);
        const auto pages = SyncSnapshot::fold(s);
        QVERIFY(pages);
        QVERIFY(pages->size() >= 3);
        for (const QByteArray& p : *pages) {
            QVERIFY(p.size() <= SyncCrypto::kMaxPlainBytes);
            QVERIFY(SyncCrypto::bucketFor(p.size()) > 0);
        }

        // In any order, back to the same records.
        QList<QByteArray> shuffled = *pages;
        std::reverse(shuffled.begin(), shuffled.end());
        const auto back = SyncSnapshot::unfold(shuffled);
        QVERIFY(back);
        QCOMPARE(back->records.size(), s.records.size());
        QCOMPARE(back->heads, s.heads);
    }

    void unfoldIsStrict() {
        const State s = bulky(9 * 1024, 1000);
        const QList<QByteArray> pages = *SyncSnapshot::fold(s);
        QString error;

        QList<QByteArray> missing = pages;
        missing.removeAt(1);
        QVERIFY(!SyncSnapshot::unfold(missing, &error));
        QList<QByteArray> twice = pages;
        twice[1] = twice[0];
        QVERIFY(!SyncSnapshot::unfold(twice, &error));
        QVERIFY(!SyncSnapshot::unfold({}, &error));
        QVERIFY(!SyncSnapshot::unfold({ QByteArray("{}") }, &error));
        QVERIFY(!SyncSnapshot::unfold({ QByteArray("not json") }, &error));

        // A record with a key off the list.
        QByteArray page = SyncSnapshot::fold(sample())->first();
        page.replace("fav:1", "bad:1");
        QVERIFY(!SyncSnapshot::unfold({ page }, &error));

        // A malformed head on page 0.
        State badHead = sample();
        badHead.heads.insert(kDevA, { 0, QByteArray(32, 'a') });
        QVERIFY(!SyncSnapshot::fold(badHead));
    }

    void aRecordTooLargeForAPageFails() {
        State s;
        SyncSnapshot::put(s, SyncKeys::msg("42", "big"), rec(1, QString(SyncCrypto::kMaxPlainBytes, QLatin1Char('x'))));
        QString error;
        QVERIFY(!SyncSnapshot::fold(s, &error));
        QVERIFY(!error.isEmpty());
    }

    void deletedMessagesLeaveTheFold() {
        // A deleted message goes with its edit; the deletion stays so no copy brings it back.
        State s = sample();
        SyncSnapshot::put(s, SyncKeys::msg("42", "m2"), rec(30, QJsonObject{ { "body", "kept" } }));
        SyncSnapshot::put(s, SyncKeys::del("42", "m1"), rec(40, QJsonObject{ { "ts", 40 } }));
        const QStringList dropped = SyncSnapshot::dropDeleted(s);
        QCOMPARE(dropped, QStringList{ SyncKeys::msg("42", "m1") });
        QVERIFY(!s.records.contains(SyncKeys::edit("42", "m1")));
        QVERIFY(s.records.contains(SyncKeys::del("42", "m1")));
        QVERIFY(s.records.contains(SyncKeys::msg("42", "m2")));
        QCOMPARE(SyncSnapshot::messageKeyOf(SyncKeys::del("42", "m1")), SyncKeys::msg("42", "m1"));
        QVERIFY(SyncSnapshot::messageKeyOf(SyncKeys::fav("1")).isEmpty());
    }

    void foldOrderIsMessageEditDeletion() {
        // Applied page after page, a message comes before its edit, and deletions come last.
        State s = sample();
        SyncSnapshot::put(s, SyncKeys::del("42", "m9"), rec(5, QJsonObject{ { "ts", 5 } }));
        const auto pages = SyncSnapshot::fold(s);
        QVERIFY(pages && pages->size() == 1);
        const auto page = SyncSnapshot::readPage(pages->first());
        QVERIFY(page);
        QStringList keys;
        for (const auto& [key, record] : page->records) keys << key;
        QCOMPARE(keys.first(), SyncKeys::msg("42", "m1"));
        QVERIFY(keys.indexOf(SyncKeys::fav("1")) < keys.indexOf(SyncKeys::edit("42", "m1")));
        QCOMPARE(keys.last(), SyncKeys::del("42", "m9"));
        QCOMPARE(page->count, 1);
    }

    void writerStreamsPagesAndCarriesRuns() {
        // Page 0: the compaction id, the hole-free heads and the runs read past holes; the count on the last page.
        State head;
        head.compactionId = QString(32, QLatin1Char('c'));
        head.fromSeq = 3;
        head.uptoSeq = 70;
        head.heads.insert(kDevA, { 5, QByteArray(32, 'a') });
        head.runs.insert(kDevA, { SyncSnapshot::Run{ 8, 9, QByteArray(32, 'p'), QByteArray(32, 'q') } });
        head.runs.insert(kDevB, { SyncSnapshot::Run{ 3, 4, QByteArray(32, 'r'), QByteArray(32, 's') } });   // no head

        SyncSnapshot::Writer writer(head);
        QVERIFY(!writer.failed());
        const QString body(1000, QLatin1Char('x'));
        QList<QByteArray> pages;
        for (int i = 0; i < 3000; ++i) {
            QVERIFY(writer.add(SyncKeys::msg("42", QStringLiteral("m%1").arg(i)), rec(100 + i, QJsonObject{ { "body", body } })));
            pages += writer.takePages();
            QVERIFY(writer.readyBytes() <= SyncCrypto::kMaxPlainBytes);   // never more than a page held
        }
        QVERIFY(writer.finish());
        pages += writer.takePages();
        QVERIFY(pages.size() >= 3);
        QCOMPARE(writer.pagesMade(), pages.size());

        for (int i = 0; i < pages.size(); ++i) {
            const auto page = SyncSnapshot::readPage(pages.at(i));
            QVERIFY(page);
            QCOMPARE(page->index, i);
            QCOMPARE(page->compactionId, head.compactionId);
            QCOMPARE(page->count, i == pages.size() - 1 ? static_cast<int>(pages.size()) : 0);
        }
        const auto state = SyncSnapshot::unfold(pages);
        QVERIFY(state);
        QCOMPARE(state->runs, head.runs);
        QCOMPARE(state->heads, head.heads);
        QCOMPARE(state->records.size(), 3000);

        // Readers keep the holes the fold lacked: 6..7 of A, 1..2 of B.
        SyncChain chain;
        QVERIFY(chain.adoptSnapshot(state->heads, state->runs));
        QCOMPARE(chain.head(kDevA).c, 5ull);
        QCOMPARE(chain.missing(kDevA), (QList<SyncChain::Range>{ { 6, 7 } }));
        QCOMPARE(chain.missing(kDevB), (QList<SyncChain::Range>{ { 1, 2 } }));

        // Without the last page, or with a page of another compaction, it does not unfold.
        QVERIFY(!SyncSnapshot::unfold(pages.mid(0, pages.size() - 1)));
        State other = head;
        other.compactionId = QString(32, QLatin1Char('d'));
        const auto otherPages = SyncSnapshot::fold(other);
        QVERIFY(otherPages);
        QList<QByteArray> mixed = pages;
        mixed[1] = otherPages->first();
        QVERIFY(!SyncSnapshot::unfold(mixed));
    }

    void dropsOldestMessagesUnderBudget() {
        State s = bulky(3000, 1000);   // ~3 MiB of messages
        SyncSnapshot::put(s, SyncKeys::edit("42", "m000000"), rec(5000, QJsonObject{ { "body", "edited" } }));
        SyncSnapshot::put(s, SyncKeys::del("42", "m000001"), rec(5001, QJsonObject{ { "ts", 1 } }));
        const qint64 before = SyncSnapshot::sealedBytes(*SyncSnapshot::fold(s));
        QVERIFY(before > 1024 * 1024 + 40);

        // To fit 1 MiB: the oldest go first, each with its edit; a deletion stays (nothing brings the message back).
        const QStringList dropped = SyncSnapshot::dropOldestMessages(s, 1024 * 1024 + 40);
        QVERIFY(!dropped.isEmpty());
        QCOMPARE(dropped.first(), SyncKeys::edit("42", "m000000"));   // the group of the oldest msg
        QVERIFY(dropped.contains(SyncKeys::msg("42", "m000000")));
        QVERIFY(!dropped.contains(SyncKeys::del("42", "m000001")));
        QVERIFY(s.records.contains(SyncKeys::del("42", "m000001")));
        QVERIFY(!s.records.contains(SyncKeys::msg("42", "m000000")));
        QVERIFY(s.records.contains(SyncKeys::msg("42", "m002999")));   // the newest stays
        QVERIFY(s.records.contains(SyncKeys::fav("9")));                // items never go
        QVERIFY(SyncSnapshot::sealedBytes(*SyncSnapshot::fold(s)) <= 1024 * 1024 + 40);

        // Under budget already: nothing goes.
        QVERIFY(SyncSnapshot::dropOldestMessages(s, before).isEmpty());

        // Only items left over the budget: they stay.
        State items;
        for (int i = 0; i < 50; ++i) SyncSnapshot::put(items, SyncKeys::fav(QString::number(i)), rec(i, true));
        QVERIFY(SyncSnapshot::dropOldestMessages(items, 10).isEmpty());
        QCOMPARE(items.records.size(), 50);
    }
};

QTEST_MAIN(TestSyncSnapshot)
#include "tst_syncsnapshot.moc"
