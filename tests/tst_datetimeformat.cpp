#include <QtTest>

#include "src/utils/DateTimeFormat.h"

class TestDateTimeFormat : public QObject {
    Q_OBJECT

    using DS = DateTimeFormat::DateStyle;
    using TS = DateTimeFormat::TimeStyle;

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_datetimeformat"));
        QSettings().clear();
        QLocale::setDefault(QLocale(QLocale::English));
    }

    void datesInEveryStyle() {
        const QDate d(2026, 9, 28);

        QCOMPARE(DateTimeFormat::formatDate(d, DS::DayMonthYearDots),    QStringLiteral("28.09.2026"));
        QCOMPARE(DateTimeFormat::formatDate(d, DS::DayMonthYearSlashes), QStringLiteral("28/09/2026"));
        QCOMPARE(DateTimeFormat::formatDate(d, DS::MonthDayYearSlashes), QStringLiteral("09/28/2026"));
        QCOMPARE(DateTimeFormat::formatDate(d, DS::YearMonthDay),        QStringLiteral("2026-09-28"));
    }

    void todayShowsOnlyTheTime() {
        DateTimeFormat& f = DateTimeFormat::instance();
        f.setDateStyle(DS::DayMonthYearDots);
        f.setTimeStyle(TS::TwentyFourHour);

        const QDateTime now(QDate::currentDate(), QTime(14, 32));
        QCOMPARE(f.messageTimestamp(now), QStringLiteral("14:32"));
    }

    void yesterdaySaysSoAndOlderShowsTheDate() {
        DateTimeFormat& f = DateTimeFormat::instance();
        const QDateTime yesterday(QDate::currentDate().addDays(-1), QTime(9, 5));

        QVERIFY(!f.messageTimestamp(yesterday).contains(f.formatDate(yesterday.date())));

        const QDateTime old(QDate(2026, 1, 2), QTime(9, 5));
        QCOMPARE(f.messageTimestamp(old), QStringLiteral("02.01.2026 09:05"));

        f.setDateStyle(DS::MonthDayYearSlashes);
        QCOMPARE(f.messageTimestamp(old), QStringLiteral("01/02/2026 09:05"));

        f.setDateStyle(DS::DayMonthYearDots);
    }

    void twelveHourClock() {
        DateTimeFormat& f = DateTimeFormat::instance();
        f.setTimeStyle(TS::TwelveHour);

        QCOMPARE(f.formatTime(QTime(14, 32)), QStringLiteral("2:32 PM"));
        QCOMPARE(f.formatTime(QTime(0, 7)), QStringLiteral("12:07 AM"));

        f.setTimeStyle(TS::TwentyFourHour);
    }

    void separatorsNameTheDay() {
        DateTimeFormat& f = DateTimeFormat::instance();

        QCOMPARE(f.daySeparator(QDate::currentDate()), QStringLiteral("label.today"));
        QCOMPARE(f.daySeparator(QDate::currentDate().addDays(-1)), QStringLiteral("label.yesterday"));
        QCOMPARE(f.daySeparator(QDate(2025, 9, 29)), QStringLiteral("Monday, 29.09.2025"));
    }

    void choicesAreRememberedAndAnnounced() {
        DateTimeFormat& f = DateTimeFormat::instance();
        QSignalSpy spy(&f, &DateTimeFormat::changed);

        f.setDateStyle(DS::YearMonthDay);
        f.setDateStyle(DS::YearMonthDay);

        QCOMPARE(spy.count(), 1);
        QCOMPARE(QSettings().value("ui/dateFormat").toString(), QStringLiteral("yyyy-MM-dd"));

        f.setDateStyle(DS::DayMonthYearDots);
    }
};

QTEST_GUILESS_MAIN(TestDateTimeFormat)
#include "tst_datetimeformat.moc"
