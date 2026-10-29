/**
 * @file tst_voicesettings.cpp
 * @brief The Voice settings are read from the file once and kept in step by their setters.
 *
 * A call asks for each person's volume and Mute for me on every update, so they are held in memory;
 * what is asked for must still be what was stored, past the cap and after a reset.
 */

#include <QtTest>

#include <QSettings>
#include <QTemporaryDir>

#include "src/voice/VoiceSettings.h"

namespace vs = synapsys::voice::settings;

class TestVoiceSettings : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_voicesettings"));
        QVERIFY(dir_.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir_.path());
    }

    void init() { vs::resetPeople(); }

    void peopleAsTheyComeUntilSet() {
        QCOMPARE(vs::volumeFor(7), 1.0);
        QVERIFY(!vs::mutedForMe(7));
        QCOMPARE(vs::peopleSet(), 0);

        vs::setVolumeFor(7, 1.5);
        vs::setMutedForMe(8, true);
        QCOMPARE(vs::volumeFor(7), 1.5);
        QVERIFY(!vs::mutedForMe(7));
        QCOMPARE(vs::volumeFor(8), 1.0);
        QVERIFY(vs::mutedForMe(8));
        QCOMPARE(vs::peopleSet(), 2);

        // Both back to the defaults: nothing is kept for them.
        vs::setVolumeFor(7, 1.0);
        vs::setMutedForMe(8, false);
        QCOMPARE(vs::peopleSet(), 0);
    }

    void aVolumeIsHeldAsItIsStored() {
        // Two decimals, as the file keeps it, and never past the loudest.
        vs::setVolumeFor(9, 0.333);
        QCOMPARE(vs::volumeFor(9), 0.33);
        vs::setVolumeFor(9, 7.0);
        QCOMPARE(vs::volumeFor(9), vs::kMaxPeerGain);
    }

    void whatIsStoredIsInTheFileToo() {
        vs::setVolumeFor(11, 0.5);
        QSettings s;
        QCOMPARE(s.value(QStringLiteral("voice/people/11")).toString(), QStringLiteral("0.50,0"));

        vs::resetPeople();
        QVERIFY(!QSettings().contains(QStringLiteral("voice/people/11")));
        QCOMPARE(vs::volumeFor(11), 1.0);
    }

    void newPeoplePastTheCapAreNotKept() {
        for (int i = 1; i <= vs::kMaxPeopleKept; ++i) vs::setMutedForMe(quint64(i), true);
        QCOMPARE(vs::peopleSet(), vs::kMaxPeopleKept);

        vs::setMutedForMe(5000, true);
        QVERIFY(!vs::mutedForMe(5000));
        QCOMPARE(vs::peopleSet(), vs::kMaxPeopleKept);

        // Those kept still change.
        vs::setVolumeFor(3, 0.25);
        QCOMPARE(vs::volumeFor(3), 0.25);
        QVERIFY(vs::mutedForMe(3));
    }

    void optionsAreReadBackAsStored() {
        synapsys::voice::VoiceOptions o = vs::options();
        o.inputGain = 9.0;  // Out of range: clamped as it is stored.
        o.voiceActivity = !o.voiceActivity;
        vs::storeOptions(o);

        const synapsys::voice::VoiceOptions back = vs::options();
        QCOMPARE(back.inputGain, 2.0);
        QCOMPARE(back.voiceActivity, o.voiceActivity);

        // And a second ask is the same.
        QCOMPARE(vs::options().inputGain, 2.0);
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestVoiceSettings)
#include "tst_voicesettings.moc"
