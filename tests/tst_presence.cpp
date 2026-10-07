/**
 * @file tst_presence.cpp
 * @brief The presence rules both sides share: names on the wire, what is stored, what is shown.
 */

#include <QtTest>

#include "src/model/Presence.h"

using namespace synapsys::model;

class TestPresence : public QObject {
    Q_OBJECT

private slots:
    void namesRoundTrip() {
        for (Presence p : { Presence::Online, Presence::Idle, Presence::DoNotDisturb, Presence::Invisible }) {
            QCOMPARE(presenceFromName(presenceName(p)), std::optional<Presence>(p));
            QCOMPARE(presenceFromStored(static_cast<int>(p)), p);
        }

        QCOMPARE(presenceName(Presence::DoNotDisturb), QStringLiteral("dnd"));
    }

    void anythingElseIsNoPresence() {
        for (const QString& name : { QString(), QStringLiteral("busy"), QStringLiteral("Online"), QStringLiteral(" idle") })
            QVERIFY(!presenceFromName(name).has_value());

        QCOMPARE(presenceFromStored(-1), Presence::Online);
        QCOMPARE(presenceFromStored(4), Presence::Online);
        QCOMPARE(presenceFromStored(255), Presence::Online);
    }

    void whatOthersSee() {
        QCOMPARE(shownPresence(Presence::Online, false), std::optional<Presence>(Presence::Online));
        QCOMPARE(shownPresence(Presence::Online, true), std::optional<Presence>(Presence::Idle));
        QCOMPARE(shownPresence(Presence::Idle, false), std::optional<Presence>(Presence::Idle));

        // Chosen by hand, it does not give way to being away.
        QCOMPARE(shownPresence(Presence::DoNotDisturb, true), std::optional<Presence>(Presence::DoNotDisturb));
        QVERIFY(!shownPresence(Presence::Invisible, false).has_value());
        QVERIFY(!shownPresence(Presence::Invisible, true).has_value());
    }

    void awayIsFiveMinutes() {
        QCOMPARE(kIdleAfterSeconds, 300);
    }
};

QTEST_APPLESS_MAIN(TestPresence)
#include "tst_presence.moc"
