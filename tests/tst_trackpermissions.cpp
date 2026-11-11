/**
 * @file tst_trackpermissions.cpp
 * @brief Who may take this device's voice and pictures: a room's screen stays in its room.
 */

#include <QtTest>

#include "src/voice/engine/TrackPermissions.h"

using synapsys::voice::TrackPermission;
using synapsys::voice::trackPermissions;

class TestTrackPermissions : public QObject {
    Q_OBJECT

private slots:
    void withOnlyAVoiceTheAudienceTakesEverything();
    void aRoomScreenGoesToTheRoomOnly();
    void aPictureNotYetNamedReachesOnlyThoseInBoth();
    void everyoneOutsideGetsNothing();

private:
    static TrackPermission of(const QVector<TrackPermission>& all, quint64 id) {
        for (const TrackPermission& p : all)
            if (p.userId == id) return p;
        return {};
    }
};

void TestTrackPermissions::withOnlyAVoiceTheAudienceTakesEverything() {
    // Nothing but the microphone: as before pictures existed, whoever hears takes all.
    const auto all = trackPermissions({ 2, 3 }, { 2 }, false, QStringLiteral("TR_mic"), {});
    QCOMPARE(all.size(), 2);
    QVERIFY(of(all, 2).all);
    QVERIFY(of(all, 3).all);
}

void TestTrackPermissions::aRoomScreenGoesToTheRoomOnly() {
    // Broadcasting to 2, 3 and 4 while sharing with one's room, 2 and 5.
    const auto all = trackPermissions({ 2, 3, 4 }, { 2, 5 }, true, QStringLiteral("TR_mic"),
                                      { QStringLiteral("TR_screen"), QStringLiteral("TR_sound") });
    QVERIFY(of(all, 2).all);
    for (const quint64 id : { 3, 4 }) {
        QVERIFY(!of(all, id).all);
        QCOMPARE(of(all, id).sids, QStringList{ QStringLiteral("TR_mic") });
    }

    // A whisper elsewhere: one's room still sees, without hearing.
    QVERIFY(!of(all, 5).all);
    QCOMPARE(of(all, 5).sids, QStringList({ QStringLiteral("TR_screen"), QStringLiteral("TR_sound") }));
}

void TestTrackPermissions::aPictureNotYetNamedReachesOnlyThoseInBoth() {
    // Set before the screen is published: those who only hear get the microphone, those who only see nothing yet.
    const auto all = trackPermissions({ 2, 3 }, { 2, 5 }, true, QStringLiteral("TR_mic"), {});
    QVERIFY(of(all, 2).all);
    QCOMPARE(of(all, 3).sids, QStringList{ QStringLiteral("TR_mic") });
    QVERIFY(of(all, 5).userId == 0);  // Not in the list: nothing.
}

void TestTrackPermissions::everyoneOutsideGetsNothing() {
    const auto all = trackPermissions({ 2 }, { 2 }, true, QString(), { QStringLiteral("TR_screen") });
    QCOMPARE(all.size(), 1);
    QVERIFY(of(all, 7).userId == 0);

    // The microphone not published yet: someone who only hears is left out until it is.
    const auto early = trackPermissions({ 3 }, { 2 }, true, QString(), { QStringLiteral("TR_screen") });
    QVERIFY(of(early, 3).userId == 0);
    QCOMPARE(of(early, 2).sids, QStringList{ QStringLiteral("TR_screen") });
}

QTEST_MAIN(TestTrackPermissions)
#include "tst_trackpermissions.moc"
