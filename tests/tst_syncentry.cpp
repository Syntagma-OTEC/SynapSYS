/**
 * @file tst_syncentry.cpp
 * @brief Sync log entries: their JSON, the hybrid clock, last writer wins, item keys and message drafts.
 */

#include <QtTest>
#include <QJsonArray>
#include <QJsonDocument>
#include <sodium.h>

#include "src/network/SyncEntry.h"

using namespace synapsys::network;

namespace {
    const QString kDevA = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString kDevB = QStringLiteral("fedcba9876543210fedcba9876543210");

    Hlc hlc(qint64 ms, quint32 n, const QString& d) {
        Hlc h;
        h.ms = ms;
        h.n = n;
        h.d = d;
        return h;
    }
}

class TestSyncEntry : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
    }

    void entryRoundTrip() {
        const SyncEntry::Draft draft = SyncEntry::item(SyncKeys::read(QStringLiteral("dm"), QStringLiteral("7")),
                                                       QJsonObject{ { "last", "m9" } });
        QVERIFY(draft.isValid());
        QCOMPARE(draft.kind, SyncCrypto::Kind::Item);
        QVERIFY(!draft.once);

        const SyncEntry first = SyncEntry::next({}, kDevA, hlc(1000, 0, kDevA), draft);
        QVERIFY(first.isValid());
        QCOMPARE(first.counter, 1ull);
        QCOMPARE(first.prev, QByteArray(32, '\0'));

        const QByteArray plain = first.serialize();
        const std::optional<SyncEntry> parsed = SyncEntry::parse(plain);
        QVERIFY(parsed);
        QCOMPARE(parsed->device, kDevA);
        QCOMPARE(parsed->counter, 1ull);
        QCOMPARE(parsed->key, QStringLiteral("read:dm:7"));
        QCOMPARE(parsed->value.toObject().value("last").toString(), QStringLiteral("m9"));
        QVERIFY(parsed->hlc == first.hlc);
        QCOMPARE(parsed->serialize(), plain);

        // The next one links to the first by its plaintext's hash.
        const SyncEntry::Head head{ 1, SyncEntry::hash(plain) };
        const SyncEntry second = SyncEntry::next(head, kDevA, hlc(1000, 1, kDevA),
                                                 SyncEntry::item(QStringLiteral("fav:12"), QJsonValue::Null));
        QCOMPARE(second.counter, 2ull);
        QCOMPARE(second.prev, head.hash);
        QVERIFY(SyncEntry::parse(second.serialize())->value.isNull());   // a deletion
    }

    void parseIsStrict() {
        const SyncEntry e = SyncEntry::next({}, kDevA, hlc(5, 0, kDevA), SyncEntry::item(QStringLiteral("saved:x"), true));
        const QJsonObject good = QJsonDocument::fromJson(e.serialize()).object();
        auto parses = [](const QJsonObject& o) { return SyncEntry::parse(QJsonDocument(o).toJson()).has_value(); };
        QVERIFY(parses(good));

        // Extra fields are ignored.
        QJsonObject extra = good;
        extra["future"] = 1;
        QVERIFY(parses(extra));

        for (const char* field : { "d", "c", "p", "t", "k", "v" }) {
            QJsonObject o = good;
            o.remove(QLatin1String(field));
            QVERIFY2(!parses(o), field);
        }
        QJsonObject o = good;
        o["c"] = 0;
        QVERIFY(!parses(o));
        o = good;
        o["c"] = 1.5;
        QVERIFY(!parses(o));
        o = good;
        o["d"] = kDevA.toUpper();
        QVERIFY(!parses(o));
        o = good;
        o["p"] = QString::fromLatin1(QByteArray(31, 'x').toBase64());
        QVERIFY(!parses(o));
        o = good;
        o["k"] = QStringLiteral("ackeys:3");
        QVERIFY(!parses(o));
        o = good;
        o["t"] = QJsonObject{ { "ms", -1 }, { "n", 0 }, { "d", kDevA } };
        QVERIFY(!parses(o));
        QVERIFY(!SyncEntry::parse("not json"));
        QVERIFY(!SyncEntry::parse("[1,2]"));
    }

    void clockTicksOnlyUp() {
        HlcClock clock(kDevA);
        const Hlc a = clock.tick(1000);
        QCOMPARE(a.ms, 1000);
        QCOMPARE(a.n, 0u);
        QCOMPARE(a.d, kDevA);

        // The same ms counts on; a wall clock going back does not take the clock back.
        const Hlc b = clock.tick(1000);
        QCOMPARE(b.ms, 1000);
        QCOMPARE(b.n, 1u);
        const Hlc c = clock.tick(500);
        QCOMPARE(c.ms, 1000);
        QCOMPARE(c.n, 2u);
        QVERIFY(a < b && b < c);
        const Hlc d = clock.tick(2000);
        QCOMPARE(d.ms, 2000);
        QCOMPARE(d.n, 0u);

        // A remote value ahead: the next local one is after it.
        const Hlc remote = hlc(5000, 7, kDevB);
        const Hlc merged = clock.merge(remote, 3000);
        QCOMPARE(merged.ms, 5000);
        QCOMPARE(merged.n, 8u);
        QVERIFY(remote < clock.tick(3000));

        // Equal ms on both sides: one above the larger counter.
        HlcClock other(kDevB, hlc(7000, 3, kDevB));
        const Hlc m2 = other.merge(hlc(7000, 9, kDevA), 100);
        QCOMPARE(m2.ms, 7000);
        QCOMPARE(m2.n, 10u);

        // A full counter moves to the next ms.
        HlcClock full(kDevA, hlc(10, 0xffffffffu, kDevA));
        const Hlc next = full.tick(10);
        QCOMPARE(next.ms, 11);
        QCOMPARE(next.n, 0u);
    }

    void clockClampsWhenFarAhead() {
        const qint64 day = HlcClock::kMaxBehindMs;
        const qint64 now = 1'800'000'000'000LL;

        // Up to a day ahead of the wall clock: written after it, as always.
        HlcClock within(kDevA, hlc(now + day, 4, kDevA));
        const Hlc a = within.tick(now);
        QCOMPARE(a.ms, now + day);
        QCOMPARE(a.n, 5u);

        // Further: just after the wall clock instead, and on up from there.
        HlcClock ahead(kDevA, hlc(now + day + 1, 4, kDevA));
        const Hlc b = ahead.tick(now);
        QCOMPARE(b.ms, now + HlcClock::kClampAheadMs);
        QCOMPARE(b.n, 0u);
        const Hlc c = ahead.tick(now + 10);
        QVERIFY(b < c);
        QCOMPARE(c.ms, now + HlcClock::kClampAheadMs);
        QCOMPARE(c.n, 1u);

        // A merged value far ahead is not written after either.
        HlcClock merged(kDevA);
        merged.merge(hlc(now + 30 * day, 0, kDevB), now);
        QCOMPARE(merged.tick(now).ms, now + HlcClock::kClampAheadMs);
    }

    void lastWriterWinsWithTies() {
        // ms first, then n, then the device id.
        QVERIFY(SyncEntry::wins(hlc(2, 0, kDevA), hlc(1, 99, kDevB)));
        QVERIFY(SyncEntry::wins(hlc(2, 1, kDevA), hlc(2, 0, kDevB)));
        QVERIFY(SyncEntry::wins(hlc(2, 1, kDevB), hlc(2, 1, kDevA)));   // "f..." after "0..."
        QVERIFY(!SyncEntry::wins(hlc(2, 1, kDevA), hlc(2, 1, kDevB)));
        QVERIFY(!SyncEntry::wins(hlc(2, 1, kDevA), hlc(2, 1, kDevA)));  // the same write does not win again
        QCOMPARE(Hlc::compare(hlc(2, 1, kDevA), hlc(2, 1, kDevA)), 0);

        // Round trip of the clock, strictly.
        const Hlc h = hlc(123456789012LL, 42, kDevB);
        QVERIFY(*Hlc::fromJson(h.toJson()) == h);
        QVERIFY(!Hlc::fromJson(QJsonObject{ { "ms", 1 }, { "n", 0 }, { "d", "nope" } }));
        QVERIFY(!Hlc::fromJson(QJsonObject{ { "ms", 1 }, { "n", -1 }, { "d", kDevA } }));
        QVERIFY(!Hlc::fromJson(QJsonValue(5)));
    }

    void itemKeysPerFamily() {
        using F = SyncKeys::Family;
        const struct {
            QString key;
            F family;
        } good[] = {
            { SyncKeys::read("channel", "55"), F::Read },
            { SyncKeys::read("dm", "7"), F::Read },
            { SyncKeys::saved("m1"), F::Saved },
            { SyncKeys::pin("conv9", "m:2"), F::Pin },
            { SyncKeys::verified("42"), F::Verified },
            { SyncKeys::agree("42"), F::Agree },
            { SyncKeys::note("42"), F::Note },
            { SyncKeys::fav("12"), F::Fav },
            { SyncKeys::notify("channel", "12"), F::Notify },
            { SyncKeys::devname(kDevA), F::DevName },
            { SyncKeys::msg("42", "abc"), F::Msg },
            { SyncKeys::edit("42", "abc"), F::Edit },
            { SyncKeys::del("42", "abc"), F::Del },
        };
        for (const auto& g : good) {
            QVERIFY2(!g.key.isEmpty(), "builder refused a valid key");
            QCOMPARE(SyncKeys::family(g.key), std::optional<F>(g.family));
        }
        QCOMPARE(SyncKeys::pin("conv9", "m:2"), QStringLiteral("pin:conv9:m:2"));   // ':' only in the last part

        // Refused parts.
        QVERIFY(SyncKeys::read("server", "1").isEmpty());
        QVERIFY(SyncKeys::verified("abc").isEmpty());
        QVERIFY(SyncKeys::msg("4x2", "a").isEmpty());
        QVERIFY(SyncKeys::msg("42", "").isEmpty());
        QVERIFY(SyncKeys::pin("a:b", "c").isEmpty());
        QVERIFY(SyncKeys::devname(kDevA.toUpper()).isEmpty());
        QVERIFY(SyncKeys::saved(QStringLiteral("a\nb")).isEmpty());
        QVERIFY(SyncKeys::saved(QString(300, QLatin1Char('x'))).isEmpty());
        for (const char* bad : { "", "read", "read:", "read:dm", "read:dm:", "ackeys:1", "unknown:1", ":x", "saved:" })
            QVERIFY2(!SyncKeys::isValid(QLatin1String(bad)), bad);

        // The switch record: one key, an item.
        QCOMPARE(SyncKeys::sys("history"), QStringLiteral("sys:history"));
        QVERIFY(SyncKeys::sys("other").isEmpty());

        // The DM identity (17d-3): one key, an item, never a message.
        QCOMPARE(SyncKeys::ident(), QStringLiteral("ident:dm"));
        QCOMPARE(SyncKeys::family(QStringLiteral("ident:dm")), SyncKeys::Family::Ident);
        QVERIFY(!SyncKeys::isValid(QStringLiteral("ident:other")));
        QVERIFY(!SyncKeys::isMessageKey(QStringLiteral("ident:dm")));
        QCOMPARE(SyncKeys::family("sys:history"), SyncKeys::Family::Sys);
        QVERIFY(SyncEntry::item("sys:history", QJsonObject{ { "enabled", false } }).isValid());
        QVERIFY(!SyncKeys::isMessageKey("sys:history"));

        // Message keys and what they name.
        QVERIFY(SyncKeys::isMessageKey("del:42:abc"));
        QVERIFY(!SyncKeys::isMessageKey("fav:1"));
        const auto ref = SyncKeys::messageRef("edit:42:a:b");
        QVERIFY(ref);
        QCOMPARE(ref->family, F::Edit);
        QCOMPARE(ref->peerUserId, QStringLiteral("42"));
        QCOMPARE(ref->messageId, QStringLiteral("a:b"));
        QVERIFY(!SyncKeys::messageRef("fav:1"));
    }

    void messageDrafts() {
        const SyncEntry::Draft m = SyncEntry::message("42", "abc", QJsonObject{ { "own", true }, { "body", "hi" }, { "ts", 5 } });
        QCOMPARE(m.key, QStringLiteral("msg:42:abc"));
        QCOMPARE(m.kind, SyncCrypto::Kind::Message);
        QVERIFY(m.once);
        QCOMPARE(m.value.toObject().value("body").toString(), QStringLiteral("hi"));

        const SyncEntry::Draft e = SyncEntry::edit("42", "abc", "hi!", 9);
        QCOMPARE(e.key, QStringLiteral("edit:42:abc"));
        QCOMPARE(e.kind, SyncCrypto::Kind::Message);
        QVERIFY(!e.once);   // later edits replace it
        QCOMPARE(e.value.toObject().value("ts").toInteger(), 9);

        const SyncEntry::Draft d = SyncEntry::removal("42", "abc", 11);
        QCOMPARE(d.key, QStringLiteral("del:42:abc"));
        QVERIFY(d.once);

        // Refused: bad parts, an empty record, message keys as items.
        QVERIFY(!SyncEntry::message("x", "abc", QJsonObject{ { "a", 1 } }).isValid());
        QVERIFY(!SyncEntry::message("42", "abc", QJsonObject{}).isValid());
        QVERIFY(!SyncEntry::edit("42", "abc", "x", -1).isValid());
        QVERIFY(!SyncEntry::item("msg:42:abc", 1).isValid());
        QVERIFY(!SyncEntry::next({}, kDevA, hlc(1, 0, kDevA), SyncEntry::Draft{}).isValid());
        QVERIFY(!SyncEntry::next({}, "nope", hlc(1, 0, kDevA), m).isValid());
        QVERIFY(!SyncEntry::next({ 3, QByteArray(5, 'x') }, kDevA, hlc(1, 0, kDevA), m).isValid());
    }
};

QTEST_MAIN(TestSyncEntry)
#include "tst_syncentry.moc"
