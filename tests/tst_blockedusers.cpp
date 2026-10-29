/**
 * @file tst_blockedusers.cpp
 * @brief The blocked list as the server hands it over, and private notes about members.
 *
 * The list arrives with a login and changes by announcement; what is in it
 * decides what every list hides, so it takes only what a server would send.
 * Notes are sealed on the device, cut to their length and cleaned of
 * anything that is not text.
 */

#include <QtTest>
#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QSignalSpy>
#include <sodium.h>

#include "src/network/BlockedUsers.h"
#include "src/network/LocalVault.h"
#include "src/network/MemberNotes.h"

using synapsys::network::BlockedUsers;
using synapsys::network::LocalVault;
using synapsys::network::MemberNotes;

namespace {
    const QString kAccount = QStringLiteral("ACC0000000000000000000000000000E");

    QJsonObject block(const QString& id, const QString& at = QStringLiteral("5")) {
        return QJsonObject{ {"userId", id}, {"at", at} };
    }
}

class TestBlockedUsers : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_blockedusers"));
        QVERIFY(dir_.isValid());
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, dir_.path());
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        BlockedUsers::instance().clear();
        MemberNotes::instance().close();
        QFile::remove(MemberNotes::pathFor(kAccount));
    }

    void cleanupTestCase() { init(); }

    void aLoginsListIsTakenAsItIs() {
        auto& blocks = BlockedUsers::instance();
        QSignalSpy changed(&blocks, &BlockedUsers::changed);
        blocks.reset(QJsonArray{ block("20", "100"), block("30") });

        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().toString(), QString());
        QVERIFY(blocks.contains(QStringLiteral("20")));
        QVERIFY(blocks.contains(QStringLiteral("30")));
        QCOMPARE(blocks.blockedAt(QStringLiteral("20")), qint64(100));
        QVERIFY(!blocks.contains(QString()));
        QVERIFY(!blocks.contains(QStringLiteral("40")));
    }

    void whatNoServerSendsIsLeftOut() {
        auto& blocks = BlockedUsers::instance();
        blocks.reset(QJsonArray{ block("0"), block("-3"), block("012"), block("abc"), block("99999999999999999999999"),
                                 QJsonValue(5), block("7", "-9") });

        QCOMPARE(blocks.size(), 1);
        QVERIFY(blocks.contains(QStringLiteral("7")));
        QCOMPARE(blocks.blockedAt(QStringLiteral("7")), qint64(0));

        // No more than a server keeps.
        QJsonArray many;
        for (int i = 1; i <= BlockedUsers::kMaxEntries + 50; ++i) many.append(block(QString::number(i)));
        blocks.reset(many);
        QCOMPARE(blocks.size(), BlockedUsers::kMaxEntries);
    }

    void changesComeOneAtATime() {
        auto& blocks = BlockedUsers::instance();
        QSignalSpy changed(&blocks, &BlockedUsers::changed);

        blocks.apply(QStringLiteral("20"), true, 9);
        blocks.apply(QStringLiteral("20"), true, 10);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().toString(), QStringLiteral("20"));
        QCOMPARE(blocks.blockedAt(QStringLiteral("20")), qint64(9));

        blocks.apply(QStringLiteral("20"), false, 0);
        blocks.apply(QStringLiteral("20"), false, 0);
        blocks.apply(QStringLiteral("x"), true, 0);
        QCOMPARE(changed.count(), 2);
        QVERIFY(blocks.isEmpty());
    }

    void aRefusalIsRememberedUntilTheirMessageComes() {
        auto& blocks = BlockedUsers::instance();
        QSignalSpy told(&blocks, &BlockedUsers::blockedByChanged);

        blocks.noteBlockedBy(QStringLiteral("20"));
        blocks.noteBlockedBy(QStringLiteral("20"));
        QVERIFY(blocks.blockedBy(QStringLiteral("20")));
        QCOMPARE(told.count(), 1);

        blocks.forgetBlockedBy(QStringLiteral("20"));
        QVERIFY(!blocks.blockedBy(QStringLiteral("20")));
        QCOMPARE(told.count(), 2);

        // Gone with the login, too.
        blocks.noteBlockedBy(QStringLiteral("30"));
        blocks.clear();
        QVERIFY(!blocks.blockedBy(QStringLiteral("30")));
    }

    void howTheyShowIsKept() {
        auto& blocks = BlockedUsers::instance();
        QSignalSpy shown(&blocks, &BlockedUsers::displayChanged);

        blocks.setDisplay(BlockedUsers::Display::Hidden);
        blocks.setDisplay(BlockedUsers::Display::Hidden);
        QCOMPARE(shown.count(), 1);
        QCOMPARE(QSettings().value(QStringLiteral("privacy/blockedMessages")).toString(), QStringLiteral("hidden"));

        blocks.setDisplay(BlockedUsers::Display::Placeholder);
        QCOMPARE(blocks.display(), BlockedUsers::Display::Placeholder);
    }

    void notesAreCleanedAndCut() {
        QCOMPARE(MemberNotes::cleaned(QStringLiteral("  met at the meetup \n")), QStringLiteral("met at the meetup"));
        QCOMPARE(MemberNotes::cleaned(QStringLiteral("a\u202Eb\u0007c\nd")), QStringLiteral("abc\nd"));
        QCOMPARE(MemberNotes::cleaned(QString(400, QLatin1Char('x'))).size(), MemberNotes::kMaxLength);

        // A cut never leaves half of a character behind.
        const QString astral = QString(MemberNotes::kMaxLength - 1, QLatin1Char('x')) + QString::fromUcs4(U"\U0001F600");
        const QString kept = MemberNotes::cleaned(astral);
        QVERIFY(!kept.back().isHighSurrogate());
    }

    void notesNeedAnOpenAccount() {
        QVERIFY(!MemberNotes::instance().setNote(QStringLiteral("20"), QStringLiteral("hi")));
        QCOMPARE(MemberNotes::instance().note(QStringLiteral("20")), QString());
    }

    void notesAreSealedAndComeBack() {
        auto& notes = MemberNotes::instance();
        notes.open(kAccount, QByteArray(32, '\x07'));
        QVERIFY(notes.setNote(QStringLiteral("20"), QStringLiteral("works on the client")));
        QVERIFY(!notes.setNote(QStringLiteral("0"), QStringLiteral("nobody")));
        QVERIFY(!notes.setNote(QStringLiteral("abc"), QStringLiteral("nobody")));

        // On disk, nothing of what was written.
        QFile file(MemberNotes::pathFor(kAccount));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("client"));
        file.close();

        notes.open(kAccount, QByteArray(32, '\x07'));
        QCOMPARE(notes.note(QStringLiteral("20")), QStringLiteral("works on the client"));

        // Blank removes it.
        QVERIFY(notes.setNote(QStringLiteral("20"), QStringLiteral("   ")));
        notes.open(kAccount, QByteArray(32, '\x07'));
        QCOMPARE(notes.note(QStringLiteral("20")), QString());

        // Another key reads nothing.
        QVERIFY(notes.setNote(QStringLiteral("21"), QStringLiteral("x")));
        notes.open(kAccount, QByteArray(32, '\x08'));
        QCOMPARE(notes.note(QStringLiteral("21")), QString());
    }

private:
    QTemporaryDir dir_;
};

QTEST_MAIN(TestBlockedUsers)
#include "tst_blockedusers.moc"
