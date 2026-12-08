/**
 * @file tst_notifysettings.cpp
 * @brief Notification settings per place: sealed, bounded, mutes that end, levels that follow their category.
 */

#include <QtTest>
#include <QSignalSpy>
#include <sodium.h>

#include "src/vault/AccountFiles.h"
#include "src/store/NotifySettings.h"

using synapsys::network::AccountFiles;
using synapsys::network::NotifySettings;
using Kind = NotifySettings::Kind;
using Level = NotifySettings::Level;

namespace {
    const QString kAccount = QStringLiteral("ACC000000000000000000000000000E1");
    constexpr qint64 kNow = 1'800'000'000'000;
    constexpr qint64 kHour = 3600 * 1000;

    QByteArray key(char fill) { return QByteArray(32, fill); }

    NotifySettings& settings() { return NotifySettings::instance(); }
}

class TestNotifySettings : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_notifysettings"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        settings().close();
        settings().setClockForTests(kNow);
        QFile::remove(NotifySettings::pathFor(kAccount));
        QSettings().remove(QStringLiteral("announcements"));
    }

    void cleanupTestCase() {
        init();
        settings().setClockForTests(0);
    }

    void closedTakesNothing() {
        QVERIFY(!settings().mute(Kind::Channel, QStringLiteral("11"), kHour));
        QVERIFY(!settings().isMuted(Kind::Channel, QStringLiteral("11")));
    }

    void levelsFollowTheirCategoryThenTheDefaults() {
        settings().open(kAccount, key('a'));
        QCOMPARE(settings().levelFor(QStringLiteral("11"), QStringLiteral("1"), false), Level::Mentions);
        QCOMPARE(settings().levelFor(QStringLiteral("11"), QStringLiteral("1"), true), Level::All);

        NotifySettings::Settings category;
        category.level = Level::Nothing;
        QVERIFY(settings().setPlace(Kind::Category, QStringLiteral("1"), category));
        QCOMPARE(settings().levelFor(QStringLiteral("11"), QStringLiteral("1"), true), Level::Nothing);

        NotifySettings::Settings own;
        own.level = Level::All;
        QVERIFY(settings().setPlace(Kind::Channel, QStringLiteral("11"), own));
        QCOMPARE(settings().levelFor(QStringLiteral("11"), QStringLiteral("1"), false), Level::All);
        QCOMPARE(settings().levelFor(QStringLiteral("12"), QStringLiteral("1"), false), Level::Nothing);

        // The defaults remove a place again.
        QVERIFY(settings().setPlace(Kind::Channel, QStringLiteral("11"), NotifySettings::Settings{}));
        QCOMPARE(settings().entries().size(), 1);
    }

    void mutesEndOnTheirOwnAndCoverACategory() {
        settings().open(kAccount, key('a'));
        QVERIFY(settings().mute(Kind::Category, QStringLiteral("1"), kHour));
        QVERIFY(settings().mute(Kind::Dm, QStringLiteral("77"), NotifySettings::kForever));
        QVERIFY(settings().channelMuted(QStringLiteral("11"), QStringLiteral("1")));
        QVERIFY(!settings().channelMuted(QStringLiteral("21"), QStringLiteral("2")));
        QCOMPARE(settings().mutedPlaces(), QStringList{ QStringLiteral("1") });

        // An hour on: the category's mute is over and forgotten; the DM's lasts.
        settings().setClockForTests(kNow + kHour + 1);
        QVERIFY(!settings().channelMuted(QStringLiteral("11"), QStringLiteral("1")));
        QVERIFY(settings().isMuted(Kind::Dm, QStringLiteral("77")));
        QCOMPARE(settings().entries().size(), 1);

        settings().unmute(Kind::Dm, QStringLiteral("77"));
        QVERIFY(settings().entries().isEmpty());

        // Lengths that make no sense are refused.
        QVERIFY(!settings().mute(Kind::Channel, QStringLiteral("11"), 0));
        QVERIFY(!settings().mute(Kind::Channel, QStringLiteral("11"), 400LL * 24 * kHour));
    }

    void ignoringEveryoneHoldsForTheCategoryToo() {
        settings().open(kAccount, key('a'));
        NotifySettings::Settings p;
        p.ignoreEveryone = true;
        QVERIFY(settings().setPlace(Kind::Category, QStringLiteral("1"), p));
        QVERIFY(settings().ignoresEveryone(QStringLiteral("11"), QStringLiteral("1")));
        QVERIFY(!settings().ignoresEveryone(QStringLiteral("11"), QString()));
    }

    void sealedAndKeptAcrossOpens() {
        settings().open(kAccount, key('a'));
        QVERIFY(settings().mute(Kind::Channel, QStringLiteral("11"), 8 * kHour));
        settings().close();

        // On disk only sealed: no id in the clear.
        QFile file(NotifySettings::pathFor(kAccount));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("\"c11\""));
        file.close();

        settings().open(kAccount, key('a'));
        QVERIFY(settings().isMuted(Kind::Channel, QStringLiteral("11")));
        QCOMPARE(settings().place(Kind::Channel, QStringLiteral("11")).mutedUntilMs, kNow + 8 * kHour);

        // Another key reads nothing.
        settings().open(kAccount, key('b'));
        QVERIFY(!settings().isMuted(Kind::Channel, QStringLiteral("11")));
    }

    void badIdsAndTheLimitAreRefused() {
        settings().open(kAccount, key('a'));
        NotifySettings::Settings p;
        p.level = Level::All;
        for (const char* bad : { "", "0", "-5", "abc", "012", "123456789012345678901" })
            QVERIFY(!settings().setPlace(Kind::Channel, QString::fromLatin1(bad), p));

        for (int i = 1; i <= NotifySettings::kMaxEntries; ++i) QVERIFY(settings().setPlace(Kind::Channel, QString::number(i), p));
        QVERIFY(!settings().setPlace(Kind::Channel, QString::number(NotifySettings::kMaxEntries + 1), p));
        // Changing one already there still works.
        p.level = Level::Nothing;
        QVERIFY(settings().setPlace(Kind::Channel, QStringLiteral("5"), p));
    }

    void oldAnnouncementChoicesMoveIn() {
        QSettings().setValue(QStringLiteral("announcements/notify/31"), QStringLiteral("off"));
        QSettings().setValue(QStringLiteral("announcements/notify/32"), QStringLiteral("mentions"));
        QSettings().setValue(QStringLiteral("announcements/notify/33"), QStringLiteral("all"));
        settings().open(kAccount, key('a'));

        QCOMPARE(settings().place(Kind::Channel, QStringLiteral("31")).level, Level::Nothing);
        QCOMPARE(settings().place(Kind::Channel, QStringLiteral("32")).level, Level::Mentions);
        QCOMPARE(settings().place(Kind::Channel, QStringLiteral("33")).level, Level::Follow);
        QVERIFY(QSettings().childGroups().contains(QStringLiteral("announcements")) == false
                || QSettings().value(QStringLiteral("announcements/notify/31")).isNull());
    }

    // 17g-2a: a conversation with someone on a linked server is muted by their store key; only a person's may be one.
    void aLinkedServersPersonIsMuted() {
        settings().open(kAccount, key('a'));
        const QString remote = QStringLiteral("r") + QString(32, QLatin1Char('f')) + QStringLiteral("-77");
        QVERIFY(settings().mute(Kind::Dm, remote, kHour));
        QVERIFY(settings().isMuted(Kind::Dm, remote));
        QVERIFY(!settings().isMuted(Kind::Dm, QStringLiteral("77")));
        QVERIFY(!settings().mute(Kind::Channel, remote, kHour));

        // Kept across opens.
        settings().close();
        settings().open(kAccount, key('a'));
        QVERIFY(settings().isMuted(Kind::Dm, remote));
        settings().unmute(Kind::Dm, remote);
        QVERIFY(!settings().isMuted(Kind::Dm, remote));
        settings().close();
    }
};

QTEST_MAIN(TestNotifySettings)
#include "tst_notifysettings.moc"
