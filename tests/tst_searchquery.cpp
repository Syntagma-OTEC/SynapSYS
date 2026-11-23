#include <QtTest>

#include "src/model/SearchText.h"
#include "src/content/SearchQuery.h"

using namespace synapsys::utils;
namespace search = synapsys::model::search;

namespace {
    SearchNames names() {
        SearchNames n;
        n.members = { { 1, QStringLiteral("Alice") }, { 2, QStringLiteral("albert") }, { 3, QStringLiteral("Bob Smith") },
                      { 4, QStringLiteral("carol") } };
        n.channels = { { QStringLiteral("100"), QStringLiteral("general") }, { QStringLiteral("101"), QStringLiteral("random") } };
        return n;
    }

    qint64 dayStart(int y, int m, int d) { return QDateTime(QDate(y, m, d), QTime(0, 0)).toMSecsSinceEpoch(); }
}

class TestSearchQuery : public QObject {
    Q_OBJECT
private slots:
    void wordsAreWhatIsNotAFilter() {
        const SearchQuery q = parseSearchQuery(QStringLiteral("deploy \"staging server\" from:alice tonight"), names());

        QCOMPARE(q.text, QStringLiteral("deploy \"staging server\" tonight"));
        QCOMPARE(q.authorIds, QVector<quint64>{ 1 });
        QVERIFY(q.problems.isEmpty());
        QVERIFY(!q.isEmpty());

        // A colon in a word that is no filter is just a word.
        QCOMPARE(parseSearchQuery(QStringLiteral("ratio 16:9"), names()).text, QStringLiteral("ratio 16:9"));
    }

    void namesWholeThenUniqueStart() {
        QCOMPARE(parseSearchQuery(QStringLiteral("from:ALICE"), names()).authorIds, QVector<quint64>{ 1 });
        QCOMPARE(parseSearchQuery(QStringLiteral("from:car"), names()).authorIds, QVector<quint64>{ 4 });
        QCOMPARE(parseSearchQuery(QStringLiteral("from:\"bob smith\""), names()).authorIds, QVector<quint64>{ 3 });
        QCOMPARE(parseSearchQuery(QStringLiteral("mentions:@carol"), names()).mentionIds, QVector<quint64>{ 4 });

        // Two start so: nobody in particular.
        const SearchQuery q = parseSearchQuery(QStringLiteral("from:al"), names());
        QVERIFY(q.authorIds.isEmpty());
        QCOMPARE(q.problems, QStringList{ QStringLiteral("from:al") });

        // Both: either.
        QCOMPARE(parseSearchQuery(QStringLiteral("from:alice from:carol"), names()).authorIds, (QVector<quint64>{ 1, 4 }));
    }

    void channelsAndKinds() {
        const SearchQuery q = parseSearchQuery(QStringLiteral("in:#general has:images has:link pinned:yes"), names());
        QCOMPARE(q.channelIds, QStringList{ QStringLiteral("100") });
        QCOMPARE(q.has, quint8(search::HasImage | search::HasLink));
        QVERIFY(q.pinned.has_value() && *q.pinned);

        QVERIFY(!parseSearchQuery(QStringLiteral("pinned:no"), names()).pinned.value());
        QCOMPARE(parseSearchQuery(QStringLiteral("has:gifs"), names()).problems, QStringList{ QStringLiteral("has:gifs") });
        QCOMPARE(parseSearchQuery(QStringLiteral("in:nowhere"), names()).problems, QStringList{ QStringLiteral("in:nowhere") });
    }

    void datesAreWholeDays() {
        SearchQuery q = parseSearchQuery(QStringLiteral("during:2026-10-05"), names());
        QCOMPARE(*q.afterMs, dayStart(2026, 10, 5) - 1);
        QCOMPARE(*q.beforeMs, dayStart(2026, 10, 6));

        q = parseSearchQuery(QStringLiteral("after:2026-10-05 before:2026-10-09"), names());
        QCOMPARE(*q.afterMs, dayStart(2026, 10, 6) - 1);
        QCOMPARE(*q.beforeMs, dayStart(2026, 10, 9));

        // The tightest wins.
        q = parseSearchQuery(QStringLiteral("before:2026-10-09 before:2026-10-07"), names());
        QCOMPARE(*q.beforeMs, dayStart(2026, 10, 7));
        QVERIFY(!parseSearchQuery(QStringLiteral("before:someday"), names()).problems.isEmpty());
    }

    void nothingToLookFor() {
        QVERIFY(parseSearchQuery(QString(), names()).isEmpty());
        QVERIFY(parseSearchQuery(QStringLiteral("  ?! "), names()).isEmpty());

        // A filter still being typed is not one yet.
        QVERIFY(parseSearchQuery(QStringLiteral("from:"), names()).isEmpty());
        QVERIFY(!parseSearchQuery(QStringLiteral("has:file"), names()).isEmpty());
    }

    void theFilterBeingTyped() {
        const QString input = QStringLiteral("deploy from:al");
        auto t = typedFilterAt(input, input.size());
        QVERIFY(t.has_value());
        QCOMPARE(t->key, QStringLiteral("from"));
        QCOMPARE(t->value, QStringLiteral("al"));
        QCOMPARE(t->start, 7);

        // The start of a key, or nothing yet after a space.
        t = typedFilterAt(QStringLiteral("deploy fr"), 9);
        QVERIFY(t && t->key.isEmpty() && t->value == QLatin1String("fr"));
        t = typedFilterAt(QStringLiteral("deploy "), 7);
        QVERIFY(t && t->key.isEmpty() && t->value.isEmpty());

        // A plain word is no filter.
        QVERIFY(!typedFilterAt(QStringLiteral("deploy"), 6).has_value());
    }

    void completingAFilter() {
        const QString input = QStringLiteral("deploy from:al tonight");
        const auto t = typedFilterAt(input, 14);
        int cursor = 0;

        QCOMPARE(completeTypedFilter(input, *t, QStringLiteral("from"), QStringLiteral("Bob Smith"), &cursor),
                 QStringLiteral("deploy from:\"Bob Smith\"  tonight"));
        QCOMPARE(cursor, 24);

        const auto empty = typedFilterAt(QStringLiteral("x "), 2);
        QCOMPARE(completeTypedFilter(QStringLiteral("x "), *empty, QStringLiteral("has"), QString(), &cursor),
                 QStringLiteral("x has:"));
        QCOMPARE(cursor, 6);
    }
};

QTEST_GUILESS_MAIN(TestSearchQuery)
#include "tst_searchquery.moc"
