/**
 * @file tst_syncitems.cpp
 * @brief The sync log controller's pure parts: link hashes and stubs, the item ledger, the writer (17d-2).
 */

#include <QtTest>
#include <sodium.h>

#include "src/network/SyncChain.h"
#include "src/network/SyncItems.h"

using namespace synapsys::network;
using Kind = SyncCrypto::Kind;

namespace {
    const QString kDev = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kOther = QStringLiteral("fedcba9876543210fedcba9876543210");

    Hlc at(qint64 ms, const QString& d = kDev) { return Hlc{ ms, 0, d }; }

    QList<SyncWriter::Result> stored(int n, qint64 from = 1) {
        QList<SyncWriter::Result> out;
        for (int i = 0; i < n; ++i) out.append(SyncWriter::Result{ from + i, {} });
        return out;
    }

    SyncWriter::Result res(qint64 seq, const char* error = "") { return { seq, QString::fromLatin1(error) }; }

    /** @brief Runs entries through a reader's chain as SyncLogController does (link hashes). */
    SyncChain::Result feed(SyncChain& chain, const SyncWriter::Out& out) {
        return chain.apply(out.entry.device, out.entry.counter, out.entry.prev, out.link);
    }
}

class TestSyncItems : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    // --- Link hashes ---

    void stubKeepsTheLink() {
        const auto e = SyncEntry::next({}, kDev, at(1000), SyncEntry::message(QStringLiteral("42"), QStringLiteral("m1"),
                                                                             QJsonObject{ { "own", true }, { "body", "hello" }, { "ts", 5 } }));
        QVERIFY(e.isValid());
        const SyncEntry stub = SyncLink::stubOf(e);
        QVERIFY(SyncLink::isStub(stub));
        QVERIFY(!SyncLink::isStub(e));
        QCOMPARE(SyncLink::linkHash(e, Kind::Message), SyncLink::linkHash(stub, Kind::Tombstone));
        QVERIFY(stub.serialize().size() < 300);

        // Parsed back, the same link.
        const auto parsed = SyncEntry::parse(stub.serialize());
        QVERIFY(parsed);
        QCOMPARE(SyncLink::linkHash(*parsed, Kind::Tombstone), SyncLink::linkHash(e, Kind::Message));

        // Another value, another link.
        SyncEntry other = e;
        other.value = QJsonObject{ { "own", true }, { "body", "bye" }, { "ts", 5 } };
        QVERIFY(SyncLink::linkHash(other, Kind::Message) != SyncLink::linkHash(e, Kind::Message));
    }

    void tagKeys() {
        QCOMPARE(SyncLink::stubTagKey(kDev, 7), QStringLiteral("stub:%1:7").arg(kDev));
        QCOMPARE(SyncLink::pageTagKey(QStringLiteral("ab"), 2), QStringLiteral("snap:ab:2"));
    }

    // --- Ledger ---

    void ledgerLastWriterWins() {
        SyncLedger ledger;
        const QString key = QStringLiteral("note:7");
        QVERIFY(ledger.offer(key, at(100), QStringLiteral("a")));
        QVERIFY(!ledger.offer(key, at(50), QStringLiteral("old")));
        QVERIFY(!ledger.offer(key, at(100), QStringLiteral("same clock")));
        QVERIFY(ledger.offer(key, at(100, kOther), QStringLiteral("tie, higher device")));
        QVERIFY(ledger.offer(key, at(200), QStringLiteral("b")));
        QCOMPARE(ledger.item(key)->vh, SyncLink::valueHash(QStringLiteral("b")));
        QVERIFY(!ledger.offer(key, Hlc{}, QStringLiteral("no clock")));
    }

    void ledgerChanges() {
        SyncLedger ledger;
        QMap<QString, QJsonValue> current{ { "note:1", "a" }, { "note:2", "b" }, { "fav:9", true } };

        // Everything new is a change; only within the prefix.
        auto changes = ledger.changes(QStringLiteral("note:"), current);
        QCOMPARE(changes.size(), 2);
        for (const auto& [k, v] : changes) ledger.noteLocal(k, at(10), v);
        QVERIFY(ledger.changes(QStringLiteral("note:"), current).isEmpty());

        // A value changed, one gone (a deletion, once).
        current["note:1"] = "a2";
        current.remove("note:2");
        changes = ledger.changes(QStringLiteral("note:"), current);
        QCOMPARE(changes.size(), 2);
        for (const auto& [k, v] : changes) {
            if (k == QLatin1String("note:2")) QVERIFY(v.isNull());
            else QCOMPARE(v.toString(), QStringLiteral("a2"));
            ledger.noteLocal(k, at(20), v);
        }
        QVERIFY(ledger.changes(QStringLiteral("note:"), current).isEmpty());

        // A value read from the log is not handed back as a change.
        QVERIFY(ledger.offer(QStringLiteral("note:3"), at(30, kOther), QStringLiteral("remote")));
        current["note:3"] = "remote";
        QVERIFY(ledger.changes(QStringLiteral("note:"), current).isEmpty());

        // A narrower prefix sees only its keys.
        current["note:30"] = "x";
        QCOMPARE(ledger.changes(QStringLiteral("note:30"), current).size(), 1);
    }

    void ledgerSeenAndJson() {
        SyncLedger ledger;
        ledger.markSeen(QStringLiteral("msg:1:a"));
        ledger.noteLocal(QStringLiteral("fav:5"), at(5), true);
        QVERIFY(ledger.seen(QStringLiteral("msg:1:a")));
        QVERIFY(!ledger.seen(QStringLiteral("msg:1:b")));

        const auto back = SyncLedger::fromJson(ledger.toJson());
        QVERIFY(back);
        QVERIFY(back->seen(QStringLiteral("msg:1:a")));
        QCOMPARE(back->item(QStringLiteral("fav:5"))->t, at(5));
        QCOMPARE(back->seenCount(), 1);

        SyncLedger cleared = *back;
        cleared.clearSeen();
        QVERIFY(!cleared.seen(QStringLiteral("msg:1:a")));

        // A malformed file does not read.
        QJsonObject bad = ledger.toJson();
        bad["i"] = QJsonObject{ { "nonsense", QJsonArray{ 1 } } };
        QVERIFY(!SyncLedger::fromJson(bad));
    }

    // --- Writer ---

    void framesNumberAndLink() {
        SyncWriter w(kDev);
        for (int i = 0; i < 5; ++i) QVERIFY(w.enqueue(SyncEntry::item(QStringLiteral("note:%1").arg(i), "x"), at(100 + i)));
        QVERIFY(w.hasWork());

        const auto frame = w.takeFrame(true, 3, 1 << 20, 256);
        QCOMPARE(frame.size(), 3);
        QVERIFY(w.inFlight());
        QVERIFY(w.takeFrame(true, 3, 1 << 20, 256).isEmpty());   // one frame at a time
        QCOMPARE(frame.at(0).entry.counter, 1ull);
        QCOMPARE(frame.at(1).entry.prev, frame.at(0).link);
        QCOMPARE(frame.at(2).entry.prev, frame.at(1).link);
        QCOMPARE(w.head().c, 3ull);

        const auto settled = w.settle(stored(3));
        QCOMPARE(settled.stored.size(), 3);
        QVERIFY(!w.inFlight());

        const auto next = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(next.size(), 2);
        QCOMPARE(next.at(0).entry.prev, frame.at(2).link);
    }

    void byteAndPinLimits() {
        SyncWriter w(kDev);
        const QString big(100 * 1024, QLatin1Char('x'));
        for (int i = 0; i < 4; ++i) QVERIFY(w.enqueue(SyncEntry::item(QStringLiteral("note:%1").arg(i), big), at(10 + i)));
        // One entry always goes, then only what fits.
        QCOMPARE(w.takeFrame(true, 64, 1000, 256).size(), 1);
        w.settle(stored(1));
        QCOMPARE(w.takeFrame(true, 64, 600 * 1024, 256).size(), 2);
        w.settle(stored(2));

        SyncWriter p(kDev);
        const QStringList pins{ QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"), QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb") };
        for (int i = 0; i < 3; ++i)
            QVERIFY(p.enqueue(SyncEntry::message(QStringLiteral("5"), QStringLiteral("m%1").arg(i), QJsonObject{ { "body", "b" } }),
                              at(20 + i), pins));
        QCOMPARE(p.takeFrame(true, 64, 1 << 20, 4).size(), 2);
    }

    void existsBecomesAStubWithTheSameLink() {
        SyncWriter w(kDev);
        SyncChain reader;
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("m"), QJsonObject{ { "body", "hi" } }), at(2));
        w.enqueue(SyncEntry::item(QStringLiteral("note:2"), "b"), at(3));
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(frame.size(), 3);
        QVERIFY(frame.at(1).once);

        // The message was there already (another device sent it): its stub goes in its place.
        const auto settled = w.settle({ res(1), res(0, "EXISTS"), res(2) });
        QCOMPARE(settled.stored.size(), 2);
        const auto again = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 1);
        QCOMPARE(again.at(0).kind, Kind::Tombstone);
        QVERIFY(!again.at(0).once);
        QCOMPARE(again.at(0).entry.counter, 2ull);
        QCOMPARE(again.at(0).link, frame.at(1).link);
        QCOMPARE(again.at(0).tagKey, SyncLink::stubTagKey(kDev, 2));
        QCOMPARE(again.at(0).full, frame.at(1).full);
        QCOMPARE(again.at(0).fullKind, Kind::Message);

        // A reader of the log sees no hole: 1, 3 (a gap for now), then the stub closes it.
        QCOMPARE(feed(reader, frame.at(0)), SyncChain::Result::Applied);
        QCOMPARE(feed(reader, frame.at(2)), SyncChain::Result::Gap);
        QCOMPARE(feed(reader, again.at(0)), SyncChain::Result::Applied);
        QVERIFY(!reader.hasGaps());
        QCOMPARE(reader.head(kDev).c, 3ull);
        // And the whole message from a sibling later is the same entry.
        QCOMPARE(feed(reader, frame.at(1)), SyncChain::Result::Duplicate);
    }

    void logFullKeepsItemsAndStubsMessages() {
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("m"), QJsonObject{ { "body", "hi" } }), at(2),
                  { QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") });
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        const auto settled = w.settle({ res(0, "LOG_FULL"), res(0, "LOG_FULL") });
        QVERIFY(settled.logFull);
        QVERIFY(settled.stored.isEmpty());

        // The item as it was (same plaintext), the message as its stub, without pins.
        const auto again = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 2);
        QCOMPARE(again.at(0).plaintext, frame.at(0).plaintext);
        QCOMPARE(again.at(1).kind, Kind::Tombstone);
        QVERIFY(again.at(1).pins.isEmpty());
        QCOMPARE(again.at(1).link, frame.at(1).link);
    }

    void disabledAndInvalid() {
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("m"), QJsonObject{ { "body", "hi" } }), at(1));
        // The switch known off: the stub goes at once, the whole entry stays for siblings.
        const auto off = w.takeFrame(false, 64, 1 << 20, 256);
        QCOMPARE(off.size(), 1);
        QCOMPARE(off.at(0).kind, Kind::Tombstone);
        QCOMPARE(off.at(0).fullKind, Kind::Message);
        QVERIFY(SyncEntry::parse(off.at(0).full));
        w.settle(stored(1));

        // Met the switch off on the server: a stub; a stub refused is dropped, the hole stays.
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("n"), QJsonObject{ { "body", "x" } }), at(2));
        w.takeFrame(true, 64, 1 << 20, 256);
        QVERIFY(w.settle({ res(0, "DISABLED") }).disabled);
        const auto stub = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(stub.at(0).kind, Kind::Tombstone);
        w.settle({ res(0, "INVALID_FORMAT") });
        QVERIFY(!w.hasWork());
    }

    void stubRulesPerKindAndError() {
        // EXISTS makes a stub of a once entry only; DISABLED and INVALID_FORMAT of a message entry only;
        // LOG_FULL of a msg entry only. Items, edits and deletions go again as they were, after a wait.
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));                               // 1
        w.enqueue(SyncEntry::item(QStringLiteral("note:2"), "b"), at(2));                               // 2
        w.enqueue(SyncEntry::item(QStringLiteral("note:3"), "c"), at(3));                               // 3
        w.enqueue(SyncEntry::edit(QStringLiteral("9"), QStringLiteral("m"), QStringLiteral("x"), 4), at(4));   // 4
        w.enqueue(SyncEntry::removal(QStringLiteral("9"), QStringLiteral("m"), 5), at(5));              // 5
        w.enqueue(SyncEntry::edit(QStringLiteral("9"), QStringLiteral("k"), QStringLiteral("y"), 6), at(6));   // 6
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("n"), QJsonObject{ { "body", "z" } }), at(7));   // 7
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(frame.size(), 7);

        const auto settled = w.settle({ res(0, "EXISTS"), res(0, "DISABLED"), res(0, "INVALID_FORMAT"), res(0, "LOG_FULL"),
                                        res(0, "LOG_FULL"), res(0, "DISABLED"), res(0, "LOG_FULL") });
        QVERIFY(settled.retry);
        QVERIFY(settled.logFull);
        QVERIFY(settled.disabled);   // the edit met the switch off

        const auto again = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 7);
        for (int i : { 0, 1, 2, 3, 4 }) {
            QCOMPARE(again.at(i).plaintext, frame.at(i).plaintext);   // as it was
            QVERIFY(again.at(i).kind != Kind::Tombstone);
        }
        QCOMPARE(again.at(5).kind, Kind::Tombstone);                  // a message entry the switch refused
        QCOMPARE(again.at(6).kind, Kind::Tombstone);                  // a msg entry past the cap
        QCOMPARE(again.at(6).link, frame.at(6).link);

        // A once deletion the log has already: its stub.
        SyncWriter d(kDev);
        d.enqueue(SyncEntry::removal(QStringLiteral("9"), QStringLiteral("m"), 5), at(5));
        d.takeFrame(true, 64, 1 << 20, 256);
        QVERIFY(!d.settle({ res(0, "EXISTS") }).retry);
        QCOMPARE(d.takeFrame(true, 64, 1 << 20, 256).at(0).kind, Kind::Tombstone);
    }

    void counterReuseAfterAnUncleanExit() {
        // Sealed 1..3 here, the state kept with 1 stored and 2..3 unanswered; the log has 1..4
        // (4 was sealed and stored before the crash, not kept). Nothing may be numbered 2..4 again.
        SyncWriter w(kDev);
        for (int i = 1; i <= 3; ++i) w.enqueue(SyncEntry::item(QStringLiteral("note:%1").arg(i), i), at(i));
        const auto frame = w.takeFrame(true, 1, 1 << 20, 256);
        w.settle(stored(1));
        w.takeFrame(true, 2, 1 << 20, 256);
        const auto kept = SyncWriter::fromJson(kDev, w.toJson());
        QVERIFY(kept);
        SyncWriter back = *kept;
        QCOMPARE(back.head().c, 3ull);
        back.enqueue(SyncEntry::item(QStringLiteral("note:9"), 9), at(9));

        // Not past the log's head, or while a frame is out: nothing changes.
        QVERIFY(!back.catchUp({ 3, QByteArray(32, 'h') }));
        const SyncEntry::Head logged{ 4, QByteArray(32, 'h') };
        QVERIFY(back.catchUp(logged));
        QCOMPARE(back.head(), logged);

        // The unanswered ones go again as drafts, numbered after the log's head, before the later draft.
        const auto again = back.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 3);
        QCOMPARE(again.at(0).entry.counter, 5ull);
        QCOMPARE(again.at(0).entry.key, QStringLiteral("note:2"));
        QCOMPARE(again.at(0).entry.prev, logged.hash);
        QCOMPARE(again.at(1).entry.key, QStringLiteral("note:3"));
        QCOMPARE(again.at(2).entry.key, QStringLiteral("note:9"));
        QCOMPARE(again.at(2).entry.counter, 7ull);
        QCOMPARE(frame.at(0).entry.counter, 1ull);
        QVERIFY(!back.catchUp({ 9, QByteArray(32, 'i') }));   // a frame is out
    }

    void deletionsAreNeverUndone() {
        // A deleted message stays deleted: the switch going off forgets what was seen, not what was deleted.
        SyncLedger ledger;
        const QString msg = SyncKeys::msg(QStringLiteral("9"), QStringLiteral("m"));
        ledger.markSeen(msg);
        ledger.markRemoved(msg);
        ledger.clearSeen();
        QVERIFY(!ledger.seen(msg));
        QVERIFY(ledger.removed(msg));
        QVERIFY(!ledger.removed(SyncKeys::msg(QStringLiteral("9"), QStringLiteral("other"))));

        // An edit before its message: held, the later one per key, kept across a restart.
        const QString edit = SyncKeys::edit(QStringLiteral("9"), QStringLiteral("k"));
        ledger.holdEdit(edit, at(10), QJsonObject{ { "body", "first" } });
        ledger.holdEdit(edit, at(5), QJsonObject{ { "body", "older" } });
        ledger.holdEdit(SyncKeys::note(QStringLiteral("1")), at(11), "not an edit");
        QCOMPARE(ledger.heldEdits(), 1);
        QCOMPARE(ledger.heldEdit(edit)->second.toObject().value("body").toString(), QStringLiteral("first"));

        const auto back = SyncLedger::fromJson(ledger.toJson());
        QVERIFY(back);
        QVERIFY(back->removed(msg));
        QCOMPARE(back->heldEdits(), 1);
        QVERIFY(back->heldEdit(edit)->first == at(10));
        SyncLedger copy = *back;
        copy.dropEdit(edit);
        QCOMPARE(copy.heldEdits(), 0);

        // A ledger file from before deletions were kept still reads.
        QJsonObject old = ledger.toJson();
        old.remove("x");
        old.remove("e");
        QVERIFY(SyncLedger::fromJson(old));
    }

    void writersThatCount() {
        const QString removed = QStringLiteral("11111111111111111111111111111111");
        const QString stranger = QStringLiteral("22222222222222222222222222222222");
        SyncGate g;
        QVERIFY(g.takeList({ kDev, kOther, removed }, kDev, 0).isEmpty());
        const qint64 now = 1'000'000;

        // Listed: counts; never listed: not.
        QVERIFY(g.admits(kOther, 10, 1, nullptr, now));
        QVERIFY(!g.admits(stranger, 10, 1, nullptr, now));

        // Removed at seq 50: what it wrote before stays, nothing after, nothing from a sibling.
        QCOMPARE(g.takeList({ kDev, kOther }, kDev, 50), QStringList{ removed });
        QVERIFY(g.admits(removed, 50, 1, nullptr, now));
        QVERIFY(!g.admits(removed, 51, 1, nullptr, now));
        QVERIFY(!g.admits(removed, 0, 0, nullptr, now));
        QVERIFY(g.listed.contains(removed));

        // A new SK from seq 100: an older one counts a while after, then only from a device still listed.
        g.noteKeys(2, 100);
        QVERIFY(g.admits(removed, 40, 1, nullptr, now));
        QVERIFY(g.admits(kOther, 100 + SyncGate::kSkvSlack + 1, 1, nullptr, now));
        g.listed.insert(stranger);   // listed once, not now
        QVERIFY(g.admits(stranger, 100 + SyncGate::kSkvSlack, 1, nullptr, now));
        QVERIFY(!g.admits(stranger, 100 + SyncGate::kSkvSlack + 1, 1, nullptr, now));
        QVERIFY(g.admits(stranger, 100 + SyncGate::kSkvSlack + 1, 2, nullptr, now));
        g.noteRow(2, 80);   // the newest SK was in use from 80 already
        QCOMPARE(g.skvSince, 80);

        // Stamped more than a day ahead: not.
        const Hlc soon{ now + SyncGate::kAheadMs, 0, kOther };
        const Hlc later{ now + SyncGate::kAheadMs + 1, 0, kOther };
        QVERIFY(g.admits(kOther, 10, 2, &soon, now));
        QVERIFY(!g.admits(kOther, 10, 2, &later, now));
        QCOMPARE(g.judge(kOther, 10, 2, &later, now), SyncGate::Verdict::Ahead);   // its link still counts
        QCOMPARE(g.judge(QString(32, QLatin1Char('3')), 10, 2, nullptr, now), SyncGate::Verdict::Unknown);
        QCOMPARE(g.judge(removed, 51, 1, nullptr, now), SyncGate::Verdict::Removed);
        QCOMPARE(g.judge(stranger, 100 + SyncGate::kSkvSlack + 1, 1, nullptr, now), SyncGate::Verdict::Refused);

        // Kept in the state file.
        const SyncGate back = SyncGate::fromJson(g.toJson());
        QCOMPARE(back.listed, g.listed);
        QCOMPARE(back.current, g.current);
        QCOMPARE(back.removedAt, g.removedAt);
        QCOMPARE(back.skv, 2u);
        QCOMPARE(back.skvSince, 80);
    }

    void pagesAreNoWritersAlone() {
        // A new device never saw the folding device listed, which was removed since: its pages count all the same.
        const QString folder = QStringLiteral("11111111111111111111111111111111");
        const qint64 now = 1'000'000;
        SyncGate fresh;
        fresh.takeList({ kDev, kOther }, kDev, 0);
        QCOMPARE(fresh.judgePage(folder, 5, 1), SyncGate::Verdict::Counts);
        QCOMPARE(fresh.judge(folder, 5, 1, nullptr, now), SyncGate::Verdict::Unknown);

        // One that saw it removed at 50: its pages folded before and committed after (fresh seqs) count too.
        SyncGate seen;
        seen.takeList({ kDev, kOther, folder }, kDev, 0);
        seen.takeList({ kDev, kOther }, kDev, 50);
        QCOMPARE(seen.judgePage(folder, 70, 1), SyncGate::Verdict::Counts);
        QCOMPARE(seen.judge(folder, 70, 1, nullptr, now), SyncGate::Verdict::Removed);

        // Only the older-SK rule holds for pages: under the old SK well after the new one, from a device not listed now.
        seen.noteKeys(2, 100);
        QCOMPARE(seen.judgePage(folder, 100 + SyncGate::kSkvSlack, 1), SyncGate::Verdict::Counts);
        QCOMPARE(seen.judgePage(folder, 100 + SyncGate::kSkvSlack + 1, 1), SyncGate::Verdict::Refused);
        QCOMPARE(seen.judgePage(kOther, 100 + SyncGate::kSkvSlack + 1, 1), SyncGate::Verdict::Counts);
    }

    void foldStopsBeforeARowItRefuses() {
        const QString folder = QStringLiteral("11111111111111111111111111111111");
        const QString stranger = QStringLiteral("22222222222222222222222222222222");
        const QString former = QStringLiteral("33333333333333333333333333333333");
        const qint64 now = 1'000'000;
        SyncGate g;
        g.takeList({ kDev, kOther, folder }, kDev, 0);
        g.takeList({ kDev, kOther }, kDev, 50);   // the folder removed at 50
        g.listed.insert(former);                  // listed once, not now, its removal not seen here
        g.noteKeys(2, 100);
        const qint64 late = 100 + SyncGate::kSkvSlack + 1;
        const auto row = [&](const QString& device, qint64 seq, bool page, quint32 skv = 2) {
            return page ? g.judgePage(device, seq, skv) : g.judge(device, seq, skv, nullptr, now);
        };

        // A page of the removed folder, entries of listed writers, then one under the old SK well after the
        // new one from a device no longer listed: it may count for a device that sees it otherwise, so it stays.
        SyncFoldLimit limit;
        QVERIFY(limit.take(60, row(folder, 60, true)));
        QVERIFY(limit.take(late, row(kOther, late, false)));
        QVERIFY(limit.take(late + 1, row(kDev, late + 1, false)));
        QVERIFY(!limit.take(late + 2, row(former, late + 2, false, 1)));
        QVERIFY(!limit.take(late + 3, row(kOther, late + 3, false)));   // nothing after it either
        QVERIFY(limit.stopped());
        QCOMPARE(limit.stoppedAt(), late + 2);
        QCOMPARE(limit.last(), late + 1);   // the commit's uptoSeq: the refused row stays in the log
        QVERIFY(!limit.unknownWriter());

        // A writer on no list: stops too, and the list is asked for.
        SyncFoldLimit unknown;
        QVERIFY(unknown.take(1, row(kOther, 1, false)));
        QVERIFY(!unknown.take(2, row(stranger, 2, false)));
        QVERIFY(unknown.unknownWriter());
        QCOMPARE(unknown.last(), 1);

        // A row that did not open or broke its chain is refused by the caller: nothing before it, nothing to commit.
        SyncFoldLimit broken;
        QVERIFY(!broken.take(7, SyncGate::Verdict::Refused));
        QCOMPARE(broken.last(), 0);
        QCOMPARE(broken.stoppedAt(), 7);
    }

    void foldDropsLateRowsOfRemovedWriters() {
        // Written after its writer's removal: nobody takes it, so the fold goes over it and drops it.
        const QString removed = QStringLiteral("11111111111111111111111111111111");
        const qint64 now = 1'000'000;
        SyncGate g;
        g.takeList({ kDev, kOther, removed }, kDev, 0);
        g.takeList({ kDev, kOther }, kDev, 50);
        QCOMPARE(g.judge(removed, 50, 1, nullptr, now), SyncGate::Verdict::Counts);   // before its removal: kept

        SyncFoldLimit limit;
        QVERIFY(limit.take(50, g.judge(removed, 50, 1, nullptr, now)));
        QVERIFY(limit.take(51, g.judge(removed, 51, 1, nullptr, now)));
        QVERIFY(limit.take(52, g.judge(kOther, 52, 1, nullptr, now)));
        QVERIFY(limit.take(53, g.judge(removed, 53, 1, nullptr, now)));
        QVERIFY(!limit.stopped());
        QCOMPARE(limit.last(), 53);   // committed over: they go with the fold
        QCOMPARE(limit.dropped(), 2);
    }

    void foldKeepsOnlyTheLinkOfRowsStampedAhead() {
        // Stamped more than a day ahead: folded over, its link in the fold's chain, its content not.
        const qint64 now = 1'000'000;
        SyncGate g;
        g.takeList({ kDev, kOther }, kDev, 0);
        SyncWriter w(kOther);
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), Hlc{ now, 0, kOther });
        w.enqueue(SyncEntry::item(QStringLiteral("note:2"), "b"), Hlc{ now + SyncGate::kAheadMs + 1, 0, kOther });
        w.enqueue(SyncEntry::item(QStringLiteral("note:3"), "c"), Hlc{ now + SyncGate::kAheadMs + 2, 0, kOther });
        const auto rows = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(rows.size(), 3);

        SyncFoldLimit limit;
        SyncChain chain;
        QStringList folded;
        for (int i = 0; i < rows.size(); ++i) {
            const SyncWriter::Out& r = rows.at(i);
            const SyncGate::Verdict v = g.judge(kOther, 10 + i, 1, &r.entry.hlc, now);
            QCOMPARE(feed(chain, r), SyncChain::Result::Applied);   // the link counts either way
            QVERIFY(limit.take(10 + i, v));
            if (v == SyncGate::Verdict::Counts) folded << r.entry.key;
        }
        QCOMPARE(folded, QStringList{ QStringLiteral("note:1") });
        QCOMPARE(limit.ahead(), 2);
        QVERIFY(!limit.stopped());
        QCOMPARE(limit.last(), 12);
        QCOMPARE(chain.head(kOther).c, 3ull);   // no hole where the content was skipped
        QVERIFY(chain.missing(kOther).isEmpty());
    }

    void foldGoesOverRowsUnreadableForAWeek() {
        // Rows nobody here can open: a week after first met they are folded over (17d-3), not blocking.
        SyncFoldLimit limit;
        QVERIFY(limit.take(10, SyncGate::Verdict::Counts));
        QVERIFY(limit.take(11, SyncGate::Verdict::Stale));
        QVERIFY(limit.take(12, SyncGate::Verdict::Counts));
        QCOMPARE(limit.stale(), 1);
        QVERIFY(!limit.stopped());
        QCOMPARE(limit.last(), 12);

        // Before the week, a row that does not open still stops the fold before it.
        SyncFoldLimit early;
        QVERIFY(early.take(10, SyncGate::Verdict::Counts));
        QVERIFY(!early.take(11, SyncGate::Verdict::Refused));
        QCOMPARE(early.stoppedAt(), 11);
    }

    void staleOnlyUnderAnSkNoDeviceHolds() {
        // 17d-3 (K1): a week after first met, under an SK version this device lacks, no newer than its newest.
        constexpr qint64 week = SyncGate::kStaleAfterMs;
        const qint64 now = 100 * week;
        const qint64 met = now - week;
        QVERIFY(SyncGate::goesStale(false, true, 2, 3, false, met, now));
        QVERIFY(SyncGate::goesStale(false, true, 3, 3, false, met, now));

        // Not before the week, nor when it was never noted.
        QVERIFY(!SyncGate::goesStale(false, true, 2, 3, false, met + 1, now));
        QVERIFY(!SyncGate::goesStale(false, true, 2, 3, false, 0, now));

        // An SK held here that does not open it (damaged, forged): never.
        QVERIFY(!SyncGate::goesStale(false, false, 2, 3, false, met, now));

        // A newer version than any held here: on its way, unless a sibling holds none of it either.
        QVERIFY(!SyncGate::goesStale(false, true, 4, 3, false, met, now));
        QVERIFY(SyncGate::goesStale(false, true, 4, 3, true, met, now));

        // A snapshot page, or a row naming no version: never.
        QVERIFY(!SyncGate::goesStale(true, true, 2, 3, false, met, now));
        QVERIFY(!SyncGate::goesStale(false, true, 0, 3, true, met, now));
    }

    void aSeedNamesTheWritersAListNoLongerHas() {
        // 17d-3: the gate as a seed, removed devices first, and read back strictly.
        const QString gone = QString(32, QLatin1Char('a'));
        const QString left = QString(32, QLatin1Char('b'));
        SyncGate old;
        old.takeList({ kDev, gone, left }, kDev, 0);
        old.takeList({ kDev, left }, kDev, 40);
        const QJsonObject json = old.seedJson();
        QCOMPARE(json.value("listed").toArray().first().toString(), gone);
        QCOMPARE(json.value("removed").toObject().value(gone).toDouble(), 40.0);
        const std::optional<SyncGate::Seed> seed = SyncGate::parseSeed(json);
        QVERIFY(seed);
        QCOMPARE(seed->listed.size(), 3);
        QCOMPARE(seed->removedAt.value(gone), 40);

        // A newcomer whose list never had it: its rows up to the removal count, later ones do not.
        SyncGate fresh;
        fresh.takeList({ QString(32, QLatin1Char('c')), left }, QString(32, QLatin1Char('c')), 0);
        QCOMPARE(fresh.judge(gone, 10, 0, nullptr, 0), SyncGate::Verdict::Unknown);
        const QStringList open = fresh.takeSeed(*seed);
        QCOMPARE(fresh.judge(gone, 10, 0, nullptr, 0), SyncGate::Verdict::Counts);
        QCOMPARE(fresh.judge(gone, 41, 0, nullptr, 0), SyncGate::Verdict::Removed);
        QVERIFY(!fresh.current.contains(gone));

        // A seeded device with no removal known, off the list here: cut later by the caller.
        QCOMPARE(open, QStringList{ kDev });
        QCOMPARE(fresh.judge(kDev, 99, 0, nullptr, 0), SyncGate::Verdict::Counts);

        // A device listed here stays as it is; of two removals the later counts.
        QVERIFY(!fresh.removedAt.contains(left));
        SyncGate::Seed later;
        later.listed = { gone };
        later.removedAt.insert(gone, 55);
        fresh.takeSeed(later);
        QCOMPARE(fresh.removedAt.value(gone), 55);
        later.removedAt.insert(gone, 20);
        fresh.takeSeed(later);
        QCOMPARE(fresh.removedAt.value(gone), 55);
    }

    void aSeedIsReadStrictly() {
        const QString id = QString(32, QLatin1Char('a'));
        const auto seedOf = [](const QJsonArray& listed, const QJsonObject& removed) {
            return SyncGate::parseSeed(QJsonObject{ { "listed", listed }, { "removed", removed } });
        };
        QVERIFY(seedOf({ id }, {}));
        QVERIFY(!seedOf({ QStringLiteral("NOTANID") }, {}));
        QVERIFY(!seedOf({ id, id }, {}));
        QVERIFY(!seedOf({ id }, { { QString(32, QLatin1Char('b')), 3 } }));   // removed but never listed
        QVERIFY(!seedOf({ id }, { { id, -1 } }));
        QVERIFY(!seedOf({ id }, { { id, 1.5 } }));
        QVERIFY(!seedOf({ id }, { { id, "3" } }));
        QVERIFY(!SyncGate::parseSeed(QJsonObject{ { "listed", QJsonArray{ id } } }));
        QVERIFY(!SyncGate::parseSeed(QJsonObject{ { "listed", QJsonArray{ id } }, { "removed", QJsonObject() }, { "x", 1 } }));
        QJsonArray many;
        for (int i = 0; i <= SyncGate::kMaxSeed; ++i) many.append(QStringLiteral("%1").arg(i, 32, 16, QLatin1Char('0')));
        QVERIFY(!seedOf(many, {}));
        many.removeLast();
        QVERIFY(seedOf(many, {}));
    }

    void unknownWritersAreHeldThroughTheFirstReadOnly() {
        const QString later = QString(32, QLatin1Char('a'));
        const QString never = QString(32, QLatin1Char('b'));

        // A read after a saved cursor holds nothing: rows of unknown writers go as before.
        SyncUnknownHold resumed;
        resumed.begin(17);
        QVERIFY(!resumed.active());
        QVERIFY(!resumed.hold(20, later));

        // From the log's start: held, and the cursor kept before the first of them.
        SyncUnknownHold hold;
        hold.begin(0);
        QVERIFY(hold.active());
        QVERIFY(hold.hold(5, later));
        QVERIFY(hold.hold(7, never));
        QVERIFY(hold.hold(9, later));
        QVERIFY(hold.holds(later));
        QCOMPARE(hold.firstSeq(), 5);
        SyncCursor c;
        c.noteRead(12);
        c.noteApplied(12);
        c.setHeld(hold.firstSeq());
        QCOMPARE(c.saved(), 4);

        // The read ends: a seed named one of them meanwhile; the other's rows are not taken.
        SyncGate gate;
        SyncGate::Seed seed;
        seed.listed = { later };
        gate.takeSeed(seed);
        const SyncUnknownHold::Outcome out = hold.end(gate);
        QCOMPARE(out.taken, (QList<qint64>{ 5, 9 }));
        QCOMPARE(out.dropped, QList<qint64>{ 7 });
        QVERIFY(!hold.active());
        QCOMPARE(hold.size(), 0);
        QVERIFY(!hold.hold(30, later));
        c.setHeld(0);
        QCOMPARE(c.saved(), 12);
    }

    void staleRowsLeaveTheGapVisible() {
        // A writer's entries 1..4; 2 and 3 went Stale. Its entry 4 is past a hole, and the hole stays (K1).
        SyncWriter w(kOther);
        for (int i = 1; i <= 4; ++i) w.enqueue(SyncEntry::item(QStringLiteral("note:%1").arg(i), "x"), Hlc{ 1000 + i, 0, kOther });
        const auto rows = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(rows.size(), 4);

        SyncChain chain;
        QCOMPARE(feed(chain, rows.at(0)), SyncChain::Result::Applied);
        QCOMPARE(feed(chain, rows.at(3)), SyncChain::Result::Gap);
        QCOMPARE(chain.head(kOther).c, 1ull);
        const QList<SyncChain::Range> missing = chain.missing(kOther);
        QCOMPARE(missing.size(), 1);
        QCOMPARE(missing.first().from, 2ull);
        QCOMPARE(missing.first().to, 3ull);
        QVERIFY(chain.hasGaps());
    }

    void catchUpPastHoles() {
        // The log has this device's 1..2 and 5..6 (3..4 withheld): the next counter is 7, linked to 6.
        SyncWriter before(kDev);
        for (int i = 1; i <= 6; ++i) before.enqueue(SyncEntry::item(QStringLiteral("note:%1").arg(i), i), at(i));
        const auto sealed = before.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(sealed.size(), 6);
        SyncChain chain;
        for (int i : { 0, 1, 4, 5 }) feed(chain, sealed.at(i));
        QCOMPARE(chain.head(kDev).c, 2ull);
        const SyncEntry::Head highest = chain.highest(kDev);
        QCOMPARE(highest.c, 6ull);
        QCOMPARE(highest.hash, sealed.at(5).link);
        QCOMPARE(chain.highest(kOther).c, 0ull);

        // A writer whose state kept only 1..2 goes on from there, not from the head below the hole.
        SyncWriter after(kDev);
        QVERIFY(after.adoptHead(chain.head(kDev)));
        after.enqueue(SyncEntry::item(QStringLiteral("note:7"), 7), at(7));
        QVERIFY(after.catchUp(highest));
        const auto next = after.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(next.at(0).entry.counter, 7ull);
        QCOMPARE(next.at(0).entry.prev, sealed.at(5).link);
        QCOMPARE(feed(chain, next.at(0)), SyncChain::Result::Gap);   // joins the run
        QCOMPARE(chain.highest(kDev).c, 7ull);

        // An entry stamped too far ahead is cached as its stub: the same link, no content.
        const SyncEntry& e = sealed.at(2).entry;
        QCOMPARE(SyncLink::linkHash(SyncLink::stubOf(e), Kind::Tombstone), SyncLink::linkHash(e, Kind::Item));
    }

    void appliedCursor() {
        SyncCursor c;
        c.noteRead(10);
        QCOMPARE(c.read(), 10);
        QCOMPARE(c.saved(), 0);    // handed over, not applied yet: not kept
        c.noteApplied(8);
        QCOMPARE(c.saved(), 8);

        // A snapshot whose pages start at 9 and are not all read: kept before its first page.
        c.setOpenSnapshot(9);
        c.noteApplied(12);
        QCOMPARE(c.saved(), 8);
        c.setOpenSnapshot(0);
        QCOMPARE(c.saved(), 12);

        // The server's upto past rows it left out: the cursor moves on, never back.
        c.noteRead(20);
        c.noteRead(15);
        QCOMPARE(c.read(), 20);
        c.restore(12);
        QCOMPARE(c.read(), 12);
        QCOMPARE(c.applied(), 12);
    }

    void unansweredGoesAgainAsItWas() {
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));
        w.enqueue(SyncEntry::item(QStringLiteral("note:2"), "b"), at(2));
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        w.requeueInFlight();
        const auto again = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 2);
        QCOMPARE(again.at(0).plaintext, frame.at(0).plaintext);
        QCOMPARE(again.at(1).plaintext, frame.at(1).plaintext);

        // Half answered: the rest goes again.
        QCOMPARE(w.settle(stored(1)).stored.size(), 1);
        QCOMPARE(w.takeFrame(true, 64, 1 << 20, 256).at(0).entry.counter, 2ull);
    }

    void dropMessageDrafts() {
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("m"), QJsonObject{ { "body", "hi" } }), at(2));
        w.dropMessageDrafts();
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(frame.size(), 1);
        QCOMPARE(frame.at(0).kind, Kind::Item);
    }

    void queueBound() {
        SyncWriter w(kDev);
        const QString big(1024 * 1024, QLatin1Char('x'));
        int taken = 0;
        while (w.enqueue(SyncEntry::item(QStringLiteral("note:%1").arg(taken), big), at(1 + taken))) ++taken;
        QVERIFY(taken >= 4 && taken <= 8);
        QVERIFY(w.draftBytes() <= SyncWriter::kMaxDraftBytes);
        QVERIFY(!w.enqueue(SyncEntry::Draft{}, at(1)));
    }

    void jsonKeepsSealedAndDrafts() {
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("m"), QJsonObject{ { "body", "hi" } }), at(2),
                  { QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa") });
        const auto frame = w.takeFrame(true, 1, 1 << 20, 256);   // the item in flight, the message a draft

        auto back = SyncWriter::fromJson(kDev, w.toJson());
        QVERIFY(back);
        QCOMPARE(back->head(), w.head());
        const auto again = back->takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 2);
        QCOMPARE(again.at(0).plaintext, frame.at(0).plaintext);
        QCOMPARE(again.at(1).entry.counter, 2ull);
        QCOMPARE(again.at(1).entry.prev, frame.at(0).link);
        QCOMPARE(again.at(1).pins.size(), 1);

        // Another device's file does not read as this one's.
        QVERIFY(!SyncWriter::fromJson(kOther, w.toJson()));
    }

    void restubFillsWhatTheServerDeleted() {
        SyncWriter w(kDev);
        w.enqueue(SyncEntry::message(QStringLiteral("9"), QStringLiteral("m"), QJsonObject{ { "body", "hi" } }), at(1));
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        w.settle(stored(1));

        // The switch went off and the server deleted it: its stub goes, with the same link; once only.
        w.restub(frame.at(0).entry, Kind::Message, frame.at(0).plaintext);
        w.restub(frame.at(0).entry, Kind::Message, frame.at(0).plaintext);
        const auto again = w.takeFrame(false, 64, 1 << 20, 256);
        QCOMPARE(again.size(), 1);
        QCOMPARE(again.at(0).kind, Kind::Tombstone);
        QCOMPARE(again.at(0).link, frame.at(0).link);

        // Not another device's entry, nor one past the head.
        SyncEntry other = frame.at(0).entry;
        other.device = kOther;
        w.restub(other, Kind::Message, other.serialize());
        SyncEntry ahead = frame.at(0).entry;
        ahead.counter = 9;
        w.settle(stored(1));
        w.restub(ahead, Kind::Message, ahead.serialize());
        QVERIFY(!w.hasWork());
    }

    void adoptHead() {
        SyncWriter w(kDev);
        const SyncEntry::Head logged{ 7, QByteArray(32, 'h') };
        QVERIFY(w.adoptHead(logged));
        w.enqueue(SyncEntry::item(QStringLiteral("note:1"), "a"), at(1));
        const auto frame = w.takeFrame(true, 64, 1 << 20, 256);
        QCOMPARE(frame.at(0).entry.counter, 8ull);
        QCOMPARE(frame.at(0).entry.prev, logged.hash);
        QVERIFY(!w.adoptHead({ 9, QByteArray(32, 'x') }));
    }
};

QTEST_GUILESS_MAIN(TestSyncItems)
#include "tst_syncitems.moc"
