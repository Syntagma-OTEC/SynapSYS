/**
 * @file tst_reminderclock.cpp
 * @brief The reminder clock both calendars and Saved wake by: order, past times, dropping, setting from inside due().
 * @author SashexSRB
 */
#include <QtTest>
#include <QDateTime>
#include <QSignalSpy>

#include "src/controllers/personal/ReminderClock.h"

using synapsys::controller::ReminderClock;

class TestReminderClock : public QObject {
    Q_OBJECT

    static qint64 now() { return QDateTime::currentMSecsSinceEpoch(); }

private slots:
    void dueInOrderWithTheirData() {
        ReminderClock clock;
        QSignalSpy spy(&clock, &ReminderClock::due);
        clock.set(QStringLiteral("b"), now() + 300, 2);
        clock.set(QStringLiteral("a"), now() + 100, 1);
        QVERIFY(spy.wait(2000));
        if (spy.size() < 2) QVERIFY(spy.wait(2000));
        QCOMPARE(spy.size(), 2);
        QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("a"));
        QCOMPARE(spy.at(0).at(1).toInt(), 1);
        QCOMPARE(spy.at(1).at(0).toString(), QStringLiteral("b"));
    }

    void aPastTimeIsDueAtOnceAndOnlyOnce() {
        ReminderClock clock;
        QSignalSpy spy(&clock, &ReminderClock::due);
        clock.set(QStringLiteral("late"), now() - 60000);
        QVERIFY(spy.wait(1000));
        QTest::qWait(200);
        QCOMPARE(spy.size(), 1);
    }

    void aKeySetAgainKeepsItsLatestTime() {
        ReminderClock clock;
        QSignalSpy spy(&clock, &ReminderClock::due);
        clock.set(QStringLiteral("k"), now() + 100);
        clock.set(QStringLiteral("k"), now() + 60000);
        QTest::qWait(400);
        QCOMPARE(spy.size(), 0);
    }

    void droppedByPrefixOrAll() {
        ReminderClock clock;
        QSignalSpy spy(&clock, &ReminderClock::due);
        clock.set(QStringLiteral("101|7|1"), now() + 100);
        clock.set(QStringLiteral("101|8|1"), now() + 100);
        clock.set(QStringLiteral("202|7|1"), now() + 100);
        clock.drop(QStringLiteral("101|7|"));
        QVERIFY(spy.wait(1000));
        QTest::qWait(200);
        QCOMPARE(spy.size(), 2);

        clock.set(QStringLiteral("x"), now() + 100);
        clock.drop(QString());
        QTest::qWait(400);
        QCOMPARE(spy.size(), 2);
    }

    void setAgainFromInsideDue() {
        ReminderClock clock;
        int told = 0;
        connect(&clock, &ReminderClock::due, &clock, [&](const QString& key) {
            if (++told == 1) clock.set(key, now() + 100);
        });
        clock.set(QStringLiteral("again"), now() + 50);
        QTRY_COMPARE_WITH_TIMEOUT(told, 2, 2000);
    }
};

QTEST_GUILESS_MAIN(TestReminderClock)
#include "tst_reminderclock.moc"
