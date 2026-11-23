/**
 * @file tst_dmhistorymode.cpp
 * @brief Switching a conversation's history on and off, between two sides.
 *
 * The property that matters: no message is kept by the side that received it
 * unless its sender kept it too and the receiver agreed to keep what that
 * sender sends, however markers and messages cross in flight. Each message
 * carries its sender's keep bit for that; see DmEnvelope. Checked by driving
 * two sides against each other through ordered queues, the way the server
 * relays them, in thousands of random interleavings, and by the plain cases
 * one at a time.
 */

#include <QtTest>
#include <QRandomGenerator>

#include <deque>
#include <map>

#include "src/controllers/dm/DmHistoryMode.h"

namespace Mode = synapsys::utils::DmHistoryMode;
namespace DmControl = synapsys::utils::DmControl;
using Kind = DmControl::Kind;

namespace {
    struct Item { bool marker = false; Kind kind = Kind::None; int message = 0; bool keep = false; };

    struct Side {
        Mode::State state;
        std::deque<Item> inbox;          ///< What the other side sent, in order.
        std::deque<bool> asked;          ///< Requests waiting for this user's answer.
        std::map<int, bool> keptSent;    ///< Per message this side sent: kept here?
        std::map<int, bool> keptReceived;///< Per message it received: kept here?
        std::map<int, bool> agreedReceived;///< Per message it received: had this side agreed to keep it?
    };

    /** @brief Sends a step's marker to @p to and applies what follows it. */
    void carryOut(Side& from, Side& to, const Mode::Step& step) {
        if (step.send != Kind::None) to.inbox.push_back({ true, step.send, 0 });
        Mode::afterSend(from.state, step);
    }

    void deliver(Side& to, Side& from) {
        if (to.inbox.empty()) return;
        const Item item = to.inbox.front();
        to.inbox.pop_front();

        if (!item.marker) {
            // As DmMessageController does: the sender's bit and this side's agreement both.
            to.keptReceived[item.message] = item.keep && to.state.keepIncoming;
            to.agreedReceived[item.message] = to.state.keepIncoming;
            return;
        }

        const Mode::Step step = Mode::received(to.state, item.kind);
        if (step.ask) to.asked.push_back(step.askKeep);
        else carryOut(to, from, step);
    }

    void answer(Side& me, Side& peer, bool yes) {
        if (me.asked.empty()) return;
        const bool keep = me.asked.front();
        me.asked.pop_front();
        carryOut(me, peer, yes ? Mode::agree(me.state, keep) : Mode::decline(keep));
    }

    void send(Side& me, Side& peer, int& nextId) {
        const int id = ++nextId;
        me.keptSent[id] = me.state.keepOutgoing;
        peer.inbox.push_back({ false, Kind::None, id, me.state.keepOutgoing });
    }
}

class TestDmHistoryMode : public QObject {
    Q_OBJECT

private slots:
    void aSwitchTakesTheOtherSidesAgreement();
    void aDeclinedRequestChangesNothing();
    void turningHistoryOffNeedsAgreementToo();
    void bothAskingForTheSameIsAgreement();
    void anUnaskedMarkerKeepsLessButNeverMore();
    void messagesInFlightAreKeptAlikeOnBothEnds();
};

void TestDmHistoryMode::aSwitchTakesTheOtherSidesAgreement() {
    Side a, b;
    a.state = b.state = { false, false, QString() };   // started ephemeral
    int id = 0;

    carryOut(a, b, Mode::request(a.state, true));
    QCOMPARE(a.state.keepOutgoing, false);              // asking changes nothing yet
    deliver(b, a);
    QCOMPARE(b.asked.size(), size_t(1));
    answer(b, a, true);
    QCOMPARE(b.state.keepOutgoing, true);               // b's direction switched at its marker
    QCOMPARE(b.state.keepIncoming, false);              // a's has not yet

    send(b, a, id);                                     // after b's marker: kept
    deliver(a, b);                                      // b's marker
    QCOMPARE(a.state.keepIncoming, true);
    QCOMPARE(a.state.keepOutgoing, true);               // a answered with its own
    deliver(a, b);                                      // the message
    deliver(b, a);                                      // a's marker
    QCOMPARE(b.state.keepIncoming, true);
    QVERIFY(a.state.agreed.isEmpty() && b.state.agreed.isEmpty());
    QCOMPARE(a.keptReceived[1], true);
    QCOMPARE(b.keptSent[1], true);
}

void TestDmHistoryMode::aDeclinedRequestChangesNothing() {
    Side a, b;

    carryOut(a, b, Mode::request(a.state, false));
    deliver(b, a);
    answer(b, a, false);
    deliver(a, b);

    QVERIFY(a.state.keepOutgoing && a.state.keepIncoming && b.state.keepOutgoing && b.state.keepIncoming);
    QVERIFY(a.state.agreed.isEmpty());

    // Asking again is possible once it was turned down.
    QCOMPARE(Mode::request(a.state, false).send, Kind::RequestOff);
}

void TestDmHistoryMode::turningHistoryOffNeedsAgreementToo() {
    Side a, b;
    carryOut(a, b, Mode::request(a.state, false));

    const Mode::Step again = Mode::request(a.state, false);
    QVERIFY(again.pending);                             // one request at a time
    QCOMPARE(again.send, Kind::None);

    deliver(b, a);
    QVERIFY(b.state.keepOutgoing && b.state.keepIncoming);   // nothing until b says yes
}

void TestDmHistoryMode::bothAskingForTheSameIsAgreement() {
    Side a, b;
    a.state = b.state = { false, false, QString() };

    carryOut(a, b, Mode::request(a.state, true));
    carryOut(b, a, Mode::request(b.state, true));
    while (!a.inbox.empty() || !b.inbox.empty()) {
        deliver(a, b);
        deliver(b, a);
    }

    QVERIFY(a.asked.empty() && b.asked.empty());        // nobody had to be asked
    QVERIFY(a.state.keepOutgoing && a.state.keepIncoming && b.state.keepOutgoing && b.state.keepIncoming);
}

void TestDmHistoryMode::anUnaskedMarkerKeepsLessButNeverMore() {
    // The other side keeping what it sends is its business; it does not make
    // this side keep it too, and what this side sends stays as it was.
    Mode::State s{ false, false, QString() };
    Mode::Step step = Mode::received(s, Kind::SetOn);
    QCOMPARE(step.send, Kind::None);
    QCOMPARE(s.keepIncoming, false);
    QCOMPARE(s.keepOutgoing, false);
    QVERIFY(!step.outgoingAfter);

    // Keeping less of what it sends is always followed.
    Mode::State kept{ true, true, QString() };
    step = Mode::received(kept, Kind::SetOff);
    QCOMPARE(kept.keepIncoming, false);
    QCOMPARE(kept.keepOutgoing, true);
    QVERIFY(!step.outgoingAfter);
}

void TestDmHistoryMode::messagesInFlightAreKeptAlikeOnBothEnds() {
    for (quint32 seed = 1; seed <= 3000; ++seed) {
        QRandomGenerator rng(seed);
        Side a, b;
        if (rng.bounded(2)) a.state = b.state = { false, false, QString() };
        int id = 0;

        for (int step = 0; step < 120; ++step) {
            switch (rng.bounded(8)) {
                case 0: send(a, b, id); break;
                case 1: send(b, a, id); break;
                case 2: carryOut(a, b, Mode::request(a.state, rng.bounded(2))); break;
                case 3: carryOut(b, a, Mode::request(b.state, rng.bounded(2))); break;
                case 4: deliver(a, b); break;
                case 5: deliver(b, a); break;
                case 6: answer(a, b, rng.bounded(3) != 0); break;
                case 7: answer(b, a, rng.bounded(3) != 0); break;
            }
        }
        // Let everything land and every question be answered.
        while (!a.inbox.empty() || !b.inbox.empty() || !a.asked.empty() || !b.asked.empty()) {
            deliver(a, b); deliver(b, a);
            answer(a, b, rng.bounded(2)); answer(b, a, rng.bounded(2));
        }

        // Kept by its receiver only if its sender kept it and the receiver
        // had agreed; and, wherever the two agreed, kept alike by both.
        auto check = [seed](const Side& sender, const Side& receiver, const char* who) {
            for (const auto& [message, kept] : sender.keptSent) {
                const bool received = receiver.keptReceived.at(message);
                const QString where = QStringLiteral("seed %1, message %2 from %3").arg(seed).arg(message).arg(QLatin1String(who));
                QVERIFY2(!received || kept, qPrintable(where));
                QVERIFY2(!received || receiver.agreedReceived.at(message), qPrintable(where));
                if (receiver.agreedReceived.at(message) == kept) QVERIFY2(received == kept, qPrintable(where));
            }
        };
        check(a, b, "a");
        check(b, a, "b");

        // Settled, neither side has agreed to keep more than the other keeps.
        QVERIFY2(!b.state.keepIncoming || a.state.keepOutgoing, qPrintable(QStringLiteral("seed %1").arg(seed)));
        QVERIFY2(!a.state.keepIncoming || b.state.keepOutgoing, qPrintable(QStringLiteral("seed %1").arg(seed)));
    }
}

QTEST_APPLESS_MAIN(TestDmHistoryMode)
#include "tst_dmhistorymode.moc"
