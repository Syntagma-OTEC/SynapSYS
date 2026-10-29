/**
 * @file tst_savedmessages.cpp
 * @brief Saved messages: sealed per account, bounded, cleaned on the way in, and reminders that show once.
 */

#include <QtTest>
#include <QSignalSpy>
#include <sodium.h>

#include "src/network/LocalVault.h"
#include "src/network/SavedMessages.h"

using synapsys::network::LocalVault;
using synapsys::network::SavedMessages;
using Entry = SavedMessages::Entry;

namespace {
    const QString kAccount = QStringLiteral("ACC000000000000000000000000000F1");
    const QString kDmId = QStringLiteral("0123456789abcdef0123456789abcdef");
    constexpr qint64 kNow = 1'800'000'000'000;
    constexpr qint64 kHour = 3600 * 1000;

    QByteArray key(char fill) { return QByteArray(32, fill); }

    SavedMessages& saved() { return SavedMessages::instance(); }

    Entry channelEntry(const QString& messageId, const QString& words = QStringLiteral("the call is on Thursday")) {
        Entry e;
        e.placeId = QStringLiteral("11");
        e.messageId = messageId;
        e.authorId = QStringLiteral("4");
        e.author = QStringLiteral("jo");
        e.where = QStringLiteral("#roadmap");
        e.text = words;
        e.sentMs = kNow - kHour;
        return e;
    }
}

class TestSavedMessages : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_savedmessages"));
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        saved().close();
        QFile::remove(SavedMessages::pathFor(kAccount));
    }

    void cleanupTestCase() { init(); }

    void closedTakesNothing() {
        QVERIFY(!saved().add(channelEntry(QStringLiteral("100"))));
        QVERIFY(saved().entries().isEmpty());
    }

    void savedComesBackSealed() {
        saved().open(kAccount, key('a'));
        QVERIFY(saved().add(channelEntry(QStringLiteral("100"))));
        Entry dm;
        dm.dm = true;
        dm.placeId = QStringLiteral("7");
        dm.messageId = kDmId;
        dm.author = QStringLiteral("robin");
        dm.text = QStringLiteral("the key is in the vault note");
        QVERIFY(saved().add(dm));

        // The last saved first; found by its message.
        QCOMPARE(saved().entries().size(), 2);
        QVERIFY(saved().entries().first().dm);
        QVERIFY(saved().containsMessage(QStringLiteral("100")));
        QVERIFY(saved().containsMessage(kDmId));

        // Nothing of it readable on disk, and all of it back under the key.
        QFile file(SavedMessages::pathFor(kAccount));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray onDisk = file.readAll();
        QVERIFY(!onDisk.contains("vault") && !onDisk.contains("roadmap"));

        saved().close();
        saved().open(kAccount, key('a'));
        QCOMPARE(saved().entries().size(), 2);
        QCOMPARE(saved().entries().last().text, QStringLiteral("the call is on Thursday"));

        // Another key opens nothing.
        saved().close();
        saved().open(kAccount, key('b'));
        QVERIFY(saved().entries().isEmpty());
    }

    void onlyRealIdsOnce() {
        saved().open(kAccount, key('a'));
        QVERIFY(saved().add(channelEntry(QStringLiteral("100"))));
        QVERIFY(!saved().add(channelEntry(QStringLiteral("100"))));
        QVERIFY(!saved().add(channelEntry(QStringLiteral("0100"))));
        QVERIFY(!saved().add(channelEntry(QStringLiteral("abc"))));

        Entry dm = channelEntry(QStringLiteral("100"));
        dm.dm = true;
        QVERIFY(!saved().add(dm));   // a DM's message is 32 hex digits
        dm.messageId = kDmId;
        QVERIFY(saved().add(dm));
    }

    void textsAreCleanedAndCut() {
        saved().open(kAccount, key('a'));
        Entry e = channelEntry(QStringLiteral("100"), QString(SavedMessages::kMaxText + 50, QLatin1Char('x')));
        e.author = QStringLiteral("jo\u202Eevil\nname");
        QVERIFY(saved().add(e));
        const Entry& kept = saved().entries().first();
        QVERIFY(kept.text.size() <= SavedMessages::kMaxText);
        QVERIFY(!kept.author.contains(QChar(0x202E)) && !kept.author.contains(QLatin1Char('\n')));
    }

    void theListIsBounded() {
        saved().open(kAccount, key('a'));
        for (int i = 1; i <= SavedMessages::kMaxEntries; ++i) QVERIFY(saved().add(channelEntry(QString::number(1000 + i))));
        QVERIFY(!saved().add(channelEntry(QStringLiteral("99"))));
        QCOMPARE(saved().entries().size(), SavedMessages::kMaxEntries);
    }

    void removeTakesOnlyItsOwn() {
        saved().open(kAccount, key('a'));
        saved().add(channelEntry(QStringLiteral("100")));
        saved().add(channelEntry(QStringLiteral("101")));
        saved().remove(channelEntry(QStringLiteral("100")).key());
        QCOMPARE(saved().entries().size(), 1);
        QVERIFY(!saved().containsMessage(QStringLiteral("100")));
        QVERIFY(saved().containsMessage(QStringLiteral("101")));
    }

    void remindersShowOnce() {
        saved().open(kAccount, key('a'));
        const Entry a = channelEntry(QStringLiteral("100"));
        const Entry b = channelEntry(QStringLiteral("101"));
        saved().add(a);
        saved().add(b);
        saved().setReminder(a.key(), kNow + 2 * kHour);
        saved().setReminder(b.key(), kNow + kHour);

        QVERIFY(saved().due(kNow).isEmpty());
        QCOMPARE(saved().nextReminderMs(), kNow + kHour);
        QCOMPARE(saved().due(kNow + 3 * kHour), (QStringList{ b.key(), a.key() }));

        // Shown once, kept over a restart; a new time shows again.
        saved().markReminded(b.key());
        saved().close();
        saved().open(kAccount, key('a'));
        QCOMPARE(saved().due(kNow + 3 * kHour), QStringList{ a.key() });
        saved().setReminder(b.key(), kNow + 4 * kHour);
        QCOMPARE(saved().due(kNow + 5 * kHour).size(), 2);

        // A time no clock reaches is no reminder.
        saved().setReminder(a.key(), std::numeric_limits<qint64>::max());
        QCOMPARE(saved().find(a.key())->remindMs, qint64(0));
    }

    void changesAreSaid() {
        saved().open(kAccount, key('a'));
        QSignalSpy spy(&saved(), &SavedMessages::changed);
        saved().add(channelEntry(QStringLiteral("100")));
        saved().setReminder(channelEntry(QStringLiteral("100")).key(), kNow + kHour);
        saved().remove(channelEntry(QStringLiteral("100")).key());
        QCOMPARE(spy.count(), 3);
    }
};

QTEST_GUILESS_MAIN(TestSavedMessages)
#include "tst_savedmessages.moc"
