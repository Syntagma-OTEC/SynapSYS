/**
 * @file tst_dmgates.cpp
 * @brief Each DM policy gate answers with its safe state while unwired, and with its wiring once wired.
 * @author SashexSRB
 */
#include <QtTest>

#include "src/controllers/dm/DmGates.h"

using synapsys::controller::DmGates;

class TestDmGates : public QObject {
    Q_OBJECT

    const QString kPeer = QStringLiteral("r0123456789abcdef0123456789abcdef-7");

private slots:
    void unwiredClosedIsOpen() {
        QVERIFY(!DmGates{}.closedFor(kPeer));
    }

    void unwiredFriendIsNoFriend() {
        QVERIFY(!DmGates{}.friendOf(kPeer));
    }

    void unwiredOnlyFriendsHolds() {
        QVERIFY(DmGates{}.onlyFriendsHolds());
    }

    void unwiredFriendRequestShowsUnderRequests() {
        QVERIFY(!DmGates{}.friendRequestFrom(kPeer));
    }

    void unwiredIsNotWired() {
        QVERIFY(!DmGates{}.wired());
        DmGates three;
        three.closed = [](const QString&) { return false; };
        three.isFriend = [](const QString&) { return false; };
        three.isFriendRequest = [](const QString&) { return false; };
        QVERIFY(!three.wired());
    }

    // Wired, each gate answers what its wiring says, in both directions.
    void wiredGatesAnswerTheirWiring() {
        for (const bool answer : { true, false }) {
            DmGates gates;
            gates.closed = [answer](const QString&) { return answer; };
            gates.isFriend = [answer](const QString&) { return answer; };
            gates.onlyFriends = [answer] { return answer; };
            gates.isFriendRequest = [answer](const QString&) { return answer; };
            QVERIFY(gates.wired());
            QCOMPARE(gates.closedFor(kPeer), answer);
            QCOMPARE(gates.friendOf(kPeer), answer);
            QCOMPARE(gates.onlyFriendsHolds(), answer);
            QCOMPARE(gates.friendRequestFrom(kPeer), answer);
        }
    }
};

QTEST_GUILESS_MAIN(TestDmGates)
#include "tst_dmgates.moc"
