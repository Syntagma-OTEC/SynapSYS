#include "src/content/IcsExport.h"
#include "src/content/IcsImport.h"

#include <QtTest>

using namespace synapsys::utils::ics;
namespace ev = synapsys::model::events;

namespace {
    /** @return A calendar file of @p events (each the lines of one VEVENT), written with CRLF. */
    QByteArray calendar(const QStringList& events) {
        QStringList lines{ QStringLiteral("BEGIN:VCALENDAR"), QStringLiteral("VERSION:2.0") };
        for (const QString& e : events) lines << QStringLiteral("BEGIN:VEVENT") << e.split(QLatin1Char('\n')) << QStringLiteral("END:VEVENT");
        lines << QStringLiteral("END:VCALENDAR");
        return lines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
    }

    qint64 utc(int y, int mo, int d, int h, int mi) {
        return QDateTime(QDate(y, mo, d), QTime(h, mi), QTimeZone::UTC).toMSecsSinceEpoch();
    }
}

class TestIcsImport : public QObject {
    Q_OBJECT

private slots:
    void aTimedEventInUtc() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:Game night\nDTSTART:20261006T170000Z\nDTEND:20261006T200000Z\nLOCATION:Garage\nDESCRIPTION:Bring snacks") }));
        QCOMPARE(p.problem, Parsed::Problem::None);
        QCOMPARE(p.events.size(), 1);
        const Imported& e = p.events.first();
        QCOMPARE(e.title, QStringLiteral("Game night"));
        QCOMPARE(e.location, QStringLiteral("Garage"));
        QCOMPARE(e.description, QStringLiteral("Bring snacks"));
        QVERIFY(!e.allDay);
        QCOMPARE(e.start.toMSecsSinceEpoch(), utc(2026, 10, 6, 17, 0));
        QCOMPARE(e.end.toMSecsSinceEpoch(), utc(2026, 10, 6, 20, 0));
        QCOMPARE(e.repeat, ev::Repeat::NoRepeat);
        QCOMPARE(e.notes, 0u);
    }

    void aZoneNamedInTheFile() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:Standup\nDTSTART;TZID=Europe/Berlin:20261006T190000\nDTEND;TZID=Europe/Berlin:20261006T200000\nRRULE:FREQ=WEEKLY;BYDAY=TU") }));
        QCOMPARE(p.events.size(), 1);
        const Imported& e = p.events.first();
        QCOMPARE(e.start.toMSecsSinceEpoch(), utc(2026, 10, 6, 17, 0));   // CEST is two hours ahead
        QCOMPARE(e.repeat, ev::Repeat::Weekly);
        QCOMPARE(e.zone, QStringLiteral("Europe/Berlin"));
        QCOMPARE(e.notes, 0u);
    }

    void aZoneNobodyKnows() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART;TZID=Nowhere/Land:20261006T190000\nDTEND;TZID=Nowhere/Land:20261006T200000") }));
        QCOMPARE(p.events.size(), 1);
        QVERIFY(p.events.first().notes & NoteZoneUnknown);
        QCOMPARE(p.events.first().start, QDateTime(QDate(2026, 10, 6), QTime(19, 0)));   // read in this device's time
    }

    void wholeDays() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:Trip\nDTSTART;VALUE=DATE:20261010\nDTEND;VALUE=DATE:20261013"),
                                         QStringLiteral("SUMMARY:One day\nDTSTART;VALUE=DATE:20261020") }));
        QCOMPARE(p.events.size(), 2);
        QVERIFY(p.events[0].allDay);
        QCOMPARE(p.events[0].start, QDateTime(QDate(2026, 10, 10), QTime(0, 0)));
        QCOMPARE(p.events[0].end, QDateTime(QDate(2026, 10, 13), QTime(0, 0)));
        QCOMPARE(p.events[1].end, QDateTime(QDate(2026, 10, 21), QTime(0, 0)));
        QVERIFY(p.events[1].notes & NoteNoEnd);
    }

    void aDurationInPlaceOfAnEnd() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:20261006T170000Z\nDURATION:PT1H30M") }));
        QCOMPARE(p.events.size(), 1);
        QCOMPARE(p.events.first().end.toMSecsSinceEpoch(), utc(2026, 10, 6, 18, 30));

        QCOMPARE(read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:20261006T170000Z\nDURATION:garbage") })).invalid, 1);
        QCOMPARE(read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:20261006T170000Z\nDURATION:P99999D") })).invalid, 1);
    }

    void noEndMeansAnHour() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:20261006T170000Z") }));
        QCOMPARE(p.events.first().end.toMSecsSinceEpoch(), utc(2026, 10, 6, 18, 0));
        QVERIFY(p.events.first().notes & NoteNoEnd);
    }

    void repeatsThatFit() {
        auto repeatOf = [](const QString& rule, const QString& start = QStringLiteral("20261006T170000Z")) {
            return read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:%1\nDTEND:%1\nRRULE:%2").arg(start, rule) }));
        };
        QCOMPARE(repeatOf(QStringLiteral("FREQ=DAILY")).events.first().repeat, ev::Repeat::Daily);
        QCOMPARE(repeatOf(QStringLiteral("FREQ=WEEKLY")).events.first().repeat, ev::Repeat::Weekly);
        QCOMPARE(repeatOf(QStringLiteral("FREQ=WEEKLY;INTERVAL=2")).events.first().repeat, ev::Repeat::Fortnightly);
        QCOMPARE(repeatOf(QStringLiteral("FREQ=MONTHLY")).events.first().repeat, ev::Repeat::Monthly);
        QCOMPARE(repeatOf(QStringLiteral("FREQ=MONTHLY;BYMONTHDAY=6")).events.first().repeat, ev::Repeat::Monthly);

        // Until a day, and for so many times.
        QCOMPARE(repeatOf(QStringLiteral("FREQ=WEEKLY;UNTIL=20261103T170000Z")).events.first().until, QDate(2026, 11, 3));
        QCOMPARE(repeatOf(QStringLiteral("FREQ=WEEKLY;COUNT=3")).events.first().until, QDate(2026, 10, 20));
        QCOMPARE(repeatOf(QStringLiteral("FREQ=DAILY;COUNT=1")).events.first().until, QDate(2026, 10, 6));
        QVERIFY(!repeatOf(QStringLiteral("FREQ=DAILY")).events.first().until.isValid());
    }

    void repeatsThatDoNotFit() {
        for (const char* rule : { "FREQ=WEEKLY;BYDAY=MO,WE,FR", "FREQ=YEARLY", "FREQ=DAILY;INTERVAL=3", "FREQ=MONTHLY;BYDAY=2TU",
                                  "FREQ=MONTHLY;BYMONTHDAY=15", "FREQ=WEEKLY;BYDAY=MO", "FREQ=HOURLY", "FREQ=DAILY;BYHOUR=9", "NONSENSE" }) {
            // A Tuesday: Monday's rule does not fit it.
            const Parsed p = read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:20261006T170000Z\nDTEND:20261006T180000Z\nRRULE:%1").arg(QLatin1String(rule)) }));
            QCOMPARE(p.events.size(), 1);
            QCOMPARE(p.events.first().repeat, ev::Repeat::NoRepeat);
            QVERIFY2(p.events.first().notes & NoteRepeatDropped, rule);
        }
    }

    void datesLeftOutAreSaid() {
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:X\nDTSTART:20261006T170000Z\nDTEND:20261006T180000Z\nRRULE:FREQ=WEEKLY\nEXDATE:20261013T170000Z") }));
        QVERIFY(p.events.first().notes & NoteDatesLeftOut);
    }

    void whatIsLeftOut() {
        const Parsed p = read(calendar({
            QStringLiteral("SUMMARY:Gone\nSTATUS:CANCELLED\nDTSTART:20261006T170000Z"),
            QStringLiteral("SUMMARY:Moved\nRECURRENCE-ID:20261013T170000Z\nDTSTART:20261013T180000Z"),
            QStringLiteral("SUMMARY:No start"),
            QStringLiteral("SUMMARY:Bad date\nDTSTART:20261340T170000Z"),
            QStringLiteral("SUMMARY:Bad time\nDTSTART:20261006T256100Z"),
            QStringLiteral("SUMMARY:Ends first\nDTSTART:20261006T170000Z\nDTEND:20261006T160000Z"),
            QStringLiteral("SUMMARY:Too long\nDTSTART:20261006T170000Z\nDTEND:20261101T170000Z"),
            QStringLiteral("SUMMARY:Long day\nDTSTART;VALUE=DATE:20261001\nDTEND;VALUE=DATE:20261030"),
            QStringLiteral("SUMMARY:Long ago\nDTSTART:19001006T170000Z"),
            QStringLiteral("SUMMARY:Far off\nDTSTART:29001006T170000Z"),
            QStringLiteral("SUMMARY:Fine\nDTSTART:20261006T170000Z\nDTEND:20261006T180000Z") }));
        QCOMPARE(p.events.size(), 1);
        QCOMPARE(p.events.first().title, QStringLiteral("Fine"));
        QCOMPARE(p.cancelled, 1);
        QCOMPARE(p.changedOccurrences, 1);
        QCOMPARE(p.invalid, 8);
    }

    void aAlarmInsideAnEventIsNotTheEvent() {
        const QByteArray file = "BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nSUMMARY:Real\r\nDTSTART:20261006T170000Z\r\nDTEND:20261006T180000Z\r\n"
                                "BEGIN:VALARM\r\nSUMMARY:Alarm words\r\nDESCRIPTION:Not the event's\r\nTRIGGER:-PT15M\r\nEND:VALARM\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        const Parsed p = read(file);
        QCOMPARE(p.events.size(), 1);
        QCOMPARE(p.events.first().title, QStringLiteral("Real"));
        QVERIFY(p.events.first().description.isEmpty());
    }

    void wordsAreUnescapedAndFoldedLinesJoined() {
        const QByteArray file = "BEGIN:VCALENDAR\nBEGIN:VEVENT\nSUMMARY:Pizza\\, then \\\\ games\nDTSTART:20261006T170000Z\nDTEND:20261006T180000Z\n"
                                "DESCRIPTION:Line one\\nLine two \\; with a long\n  continuation\n\tand a tab\nEND:VEVENT\nEND:VCALENDAR\n";
        const Parsed p = read(file);
        QCOMPARE(p.events.size(), 1);
        QCOMPARE(p.events.first().title, QStringLiteral("Pizza, then \\ games"));
        QCOMPARE(p.events.first().description, QStringLiteral("Line one\nLine two ; with a long continuationand a tab"));
    }

    void aByteOrderMarkAndLowerCase() {
        const QByteArray file = QByteArray("\xEF\xBB\xBF") + "begin:vcalendar\r\nbegin:vevent\r\nsummary:Hi\r\ndtstart:20261006T170000Z\r\ndtend:20261006T180000Z\r\nend:vevent\r\nend:vcalendar\r\n";
        const Parsed p = read(file);
        QCOMPARE(p.events.size(), 1);
        QCOMPARE(p.events.first().title, QStringLiteral("Hi"));
    }

    void textIsCleanedAndCut() {
        QString longTitle(400, QLatin1Char('a'));
        const Parsed p = read(calendar({ QStringLiteral("SUMMARY:%1hidden%2 %3\nDTSTART:20261006T170000Z\nDTEND:20261006T180000Z").arg(QChar(0x202E)).arg(QChar(0x07)).arg(longTitle) }));
        QCOMPARE(p.events.size(), 1);
        QVERIFY(p.events.first().title.size() <= ev::kMaxTitleChars);
        QVERIFY(!p.events.first().title.contains(QChar(0x202E)));
        QVERIFY(!p.events.first().title.contains(QChar(0x07)));
        QVERIFY(p.events.first().notes & NoteTextCut);
    }

    void aTitleOfNoWordsIsLeftEmpty() {
        const Parsed p = read(calendar({ QStringLiteral("DTSTART:20261006T170000Z\nDTEND:20261006T180000Z") }));
        QCOMPARE(p.events.size(), 1);
        QVERIFY(p.events.first().title.isEmpty());
    }

    void onlyCalendarsAreRead() {
        QCOMPARE(read(QByteArray("hello")).problem, Parsed::Problem::NotACalendar);
        QCOMPARE(read(QByteArray()).problem, Parsed::Problem::NotACalendar);
        QCOMPARE(read(QByteArray("BEGIN:VCARD\r\nEND:VCARD\r\n")).problem, Parsed::Problem::NotACalendar);
        QCOMPARE(read(QByteArray(1024 * 1024 + 1, 'x')).problem, Parsed::Problem::TooLarge);
    }

    void aCalendarOfNothingIsFine() {
        const Parsed p = read(QByteArray("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nEND:VCALENDAR\r\n"));
        QCOMPARE(p.problem, Parsed::Problem::None);
        QVERIFY(p.events.isEmpty());
    }

    void onlySoManyAreTaken() {
        QStringList many;
        for (int i = 0; i < kMaxImported + 30; ++i)
            many << QStringLiteral("SUMMARY:E%1\nDTSTART:20261006T170000Z\nDTEND:20261006T180000Z").arg(i);
        const Parsed p = read(calendar(many));
        QCOMPARE(p.events.size(), kMaxImported);
        QCOMPARE(p.beyondLimit, 30);
        QCOMPARE(p.events.first().title, QStringLiteral("E0"));
    }

    void anUnclosedEventIsNotTaken() {
        const Parsed p = read(QByteArray("BEGIN:VCALENDAR\r\nBEGIN:VEVENT\r\nSUMMARY:Half\r\nDTSTART:20261006T170000Z\r\n"));
        QVERIFY(p.events.isEmpty());
    }

    void garbageInsideDoesNotBreakIt() {
        const QByteArray file = "BEGIN:VCALENDAR\r\n;;;::\r\n=\r\nBEGIN:VEVENT\r\nSUMMARY;X=\"a:b;c\":Quoted\r\nDTSTART;TZID=\"Europe/Berlin\":20261006T190000\r\n"
                                "DTEND;TZID=\"Europe/Berlin\":20261006T200000\r\n:novalue\r\nNAME\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
        const Parsed p = read(file);
        QCOMPARE(p.events.size(), 1);
        QCOMPARE(p.events.first().title, QStringLiteral("Quoted"));
    }

    void whatTheExportWritesComesBack() {
        Event out;
        out.uid = QStringLiteral("event-1@synapsys");
        out.title = QStringLiteral("Game night, with; commas");
        out.description = QStringLiteral("Line one\nLine two");
        out.location = QStringLiteral("Garage");
        out.startMs = utc(2026, 10, 6, 17, 0);
        out.endMs = utc(2026, 10, 6, 20, 0);
        out.repeat = ev::Repeat::Fortnightly;
        out.untilMs = utc(2026, 12, 1, 0, 0);
        out.zone = QStringLiteral("Europe/Berlin");

        const Parsed p = read(write(out));
        QCOMPARE(p.events.size(), 1);
        const Imported& e = p.events.first();
        QCOMPARE(e.title, out.title);
        QCOMPARE(e.description, out.description);
        QCOMPARE(e.location, out.location);
        QCOMPARE(e.start.toMSecsSinceEpoch(), out.startMs);
        QCOMPARE(e.end.toMSecsSinceEpoch(), out.endMs);
        QCOMPARE(e.repeat, ev::Repeat::Fortnightly);
        QVERIFY(e.until.isValid());
    }

    void fuzzNeverCrashes() {
        // Pieces of a real file, cut and joined at random: whatever comes, it is read or refused, never a crash.
        const QByteArray base = calendar({ QStringLiteral("SUMMARY:A\nDTSTART;TZID=Europe/Berlin:20261006T190000\nDTEND:20261006T200000Z\nRRULE:FREQ=WEEKLY;COUNT=5;BYDAY=TU\nDESCRIPTION:x\\ny\nEXDATE:20261013T170000Z") });
        QRandomGenerator rng(12345);
        for (int round = 0; round < 3000; ++round) {
            QByteArray mutated = base;
            const int edits = 1 + int(rng.bounded(6));
            for (int i = 0; i < edits && !mutated.isEmpty(); ++i) {
                const int at = int(rng.bounded(quint32(mutated.size())));
                switch (rng.bounded(4)) {
                    case 0: mutated.remove(at, 1 + int(rng.bounded(8))); break;
                    case 1: mutated.insert(at, QByteArray(1, char(rng.bounded(256)))); break;
                    case 2: mutated.insert(at, mutated.mid(int(rng.bounded(quint32(mutated.size()))), 12)); break;
                    default: mutated[at] = char(rng.bounded(256)); break;
                }
            }
            const Parsed p = read(mutated);
            QVERIFY(p.events.size() <= kMaxImported);
            for (const Imported& e : p.events) {
                QVERIFY(e.start.isValid() && e.end.isValid());
                QVERIFY(e.start <= e.end);
                QVERIFY(e.title.size() <= ev::kMaxTitleChars);
                QVERIFY(e.start.msecsTo(e.end) <= ev::kMaxDurationMs + 3600 * 1000);
            }
        }
    }
};

QTEST_MAIN(TestIcsImport)
#include "tst_icsimport.moc"
