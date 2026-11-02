/**
 * @file tst_voicegate.cpp
 * @brief When the microphone opens: past the voice-activity mark, or while push to talk is held, and a little after.
 */

#include <QtTest>

#include "src/voice/VoiceGate.h"

using synapsys::voice::VoiceGate;

class TestVoiceGate : public QObject {
    Q_OBJECT

private slots:
    void voiceActivityOpensPastTheMark();
    void voiceActivityHoldsAfterTalking();
    void pushToTalkOpensOnlyWhileHeld();
    void pushToTalkLetsTheLastWordOut();
    void switchingModesStartsClosed();
    void levelsAreMeasuredInDbfs();
};

void TestVoiceGate::voiceActivityOpensPastTheMark() {
    VoiceGate g;
    g.setThresholdDb(-40);
    QVERIFY(!g.frame(-60));
    QVERIFY(g.frame(-40));
    QVERIFY(g.frame(-10));
}

void TestVoiceGate::voiceActivityHoldsAfterTalking() {
    VoiceGate g;
    g.setThresholdDb(-40);
    QVERIFY(g.frame(-20));

    // Open for the hold, then shut.
    int open = 0;
    for (int i = 0; i < 100; ++i) open += g.frame(-80) ? 1 : 0;
    QCOMPARE(open, VoiceGate::kActivityHoldMs / VoiceGate::kFrameMs - 1);
    QVERIFY(!g.frame(-80));
}

void TestVoiceGate::pushToTalkOpensOnlyWhileHeld() {
    VoiceGate g;
    g.setVoiceActivity(false);
    QVERIFY(!g.frame(0));

    g.setPushHeld(true);
    QVERIFY(g.frame(-100));
    QVERIFY(g.frame(0));
}

void TestVoiceGate::pushToTalkLetsTheLastWordOut() {
    VoiceGate g;
    g.setVoiceActivity(false);
    g.setPushHeld(true);
    QVERIFY(g.frame(-100));
    g.setPushHeld(false);

    int open = 0;
    for (int i = 0; i < 100; ++i) open += g.frame(0) ? 1 : 0;
    QCOMPARE(open, VoiceGate::kPushReleaseMs / VoiceGate::kFrameMs - 1);

    // Letting go twice does not start the tail again.
    g.setPushHeld(false);
    QVERIFY(!g.frame(0));
}

void TestVoiceGate::switchingModesStartsClosed() {
    VoiceGate g;
    QVERIFY(g.frame(0));
    g.setVoiceActivity(false);
    QVERIFY(!g.frame(0));
    g.setVoiceActivity(true);
    QVERIFY(!g.frame(-90));
}

void TestVoiceGate::levelsAreMeasuredInDbfs() {
    const float silence[480] = {};
    QCOMPARE(VoiceGate::levelDb(silence, 480), VoiceGate::kFloorDb);
    QCOMPARE(VoiceGate::levelDb(silence, 0), VoiceGate::kFloorDb);

    float full[480];
    for (float& s : full) s = 1.0f;
    QVERIFY(qAbs(VoiceGate::levelDb(full, 480)) < 0.01);

    float half[480];
    for (float& s : half) s = 0.5f;
    QVERIFY(qAbs(VoiceGate::levelDb(half, 480) + 6.02) < 0.05);
}

QTEST_GUILESS_MAIN(TestVoiceGate)
#include "tst_voicegate.moc"
