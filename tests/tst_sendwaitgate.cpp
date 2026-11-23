/**
 * @file tst_sendwaitgate.cpp
 * @brief A send shows as waiting once it is old enough, and the gate wakes its owner then.
 * @author SashexSRB
 */
#include <QtTest>
#include <QDateTime>
#include <QSignalSpy>

#include "src/controllers/chat/SendWaitGate.h"

using synapsys::controller::SendWaitGate;

class TestSendWaitGate : public QObject {
    Q_OBJECT

private slots:
    void shownOnceOldEnough() {
        const qint64 now = 1'000'000;
        QVERIFY(!SendWaitGate::shown(now - 1000, now));
        QVERIFY(!SendWaitGate::shown(now - SendWaitGate::kShownAfterMs + 1, now));
        QVERIFY(SendWaitGate::shown(now - SendWaitGate::kShownAfterMs, now));
        QVERIFY(SendWaitGate::shown(0, now));   // an unknown time counts as old
    }

    // Asked for a young send, it wakes once that send is old enough; for an old one, never.
    void wakesWhenDue() {
        SendWaitGate gate;
        QSignalSpy due(&gate, &SendWaitGate::due);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        gate.wakeFor(now - SendWaitGate::kShownAfterMs - 10, now);
        QVERIFY(!due.wait(200));

        gate.wakeFor(now - SendWaitGate::kShownAfterMs + 150, now);
        QVERIFY(!due.wait(80));
        QVERIFY(due.wait(1000));
        QCOMPARE(due.size(), 1);
    }

    // Two sends: the younger one does not push back the wake-up the older one needs.
    void theOlderSendSetsTheTime() {
        SendWaitGate gate;
        QSignalSpy due(&gate, &SendWaitGate::due);
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        gate.wakeFor(now - SendWaitGate::kShownAfterMs + 100, now);
        gate.wakeFor(now - 1000, now);
        QVERIFY(due.wait(600));
    }
};

QTEST_GUILESS_MAIN(TestSendWaitGate)
#include "tst_sendwaitgate.moc"
