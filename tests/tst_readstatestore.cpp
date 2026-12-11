#include <QtTest>

#include "src/vault/AccountFiles.h"
#include "src/store/ReadStateStore.h"

using synapsys::network::AccountFiles;
using synapsys::network::ReadStateStore;

class TestReadStateStore : public QObject {
    Q_OBJECT

    const QString kAccount = QStringLiteral("0123456789ABCDEF0123456789ABCDEF");

    QString path() const { return AccountFiles::dataDir() + "/read_state_" + kAccount + ".json"; }

private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_readstatestore"));
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() { QFile::remove(path()); }
    void cleanupTestCase() { QFile::remove(path()); }

    void aNewAccountHasReadNothing() {
        ReadStateStore store(kAccount);
        QVERIFY(store.lastRead(QStringLiteral("7")).isEmpty());
    }

    void positionsOnlyMoveForward() {
        ReadStateStore store(kAccount);
        QVERIFY(store.setLastRead(QStringLiteral("7"), QStringLiteral("500")));
        QVERIFY(!store.setLastRead(QStringLiteral("7"), QStringLiteral("400")));
        QVERIFY(!store.setLastRead(QStringLiteral("7"), QStringLiteral("500")));
        QCOMPARE(store.lastRead(QStringLiteral("7")), QStringLiteral("500"));

        QVERIFY(store.setLastRead(QStringLiteral("7"), QStringLiteral("501")));
        QCOMPARE(store.lastRead(QStringLiteral("7")), QStringLiteral("501"));
    }

    void unreadFromOnlyMovesBack() {
        ReadStateStore store(kAccount);
        QVERIFY(!store.unreadFrom(QStringLiteral("7"), QStringLiteral("400")));   // never read here
        QVERIFY(store.setLastRead(QStringLiteral("7"), QStringLiteral("500")));

        QVERIFY(store.unreadFrom(QStringLiteral("7"), QStringLiteral("450")));
        QCOMPARE(store.lastRead(QStringLiteral("7")), QStringLiteral("449"));

        // Already unread from there on, and junk.
        QVERIFY(!store.unreadFrom(QStringLiteral("7"), QStringLiteral("460")));
        QVERIFY(!store.unreadFrom(QStringLiteral("7"), QStringLiteral("1")));
        QVERIFY(!store.unreadFrom(QStringLiteral("7"), QStringLiteral("x")));
        QCOMPARE(store.lastRead(QStringLiteral("7")), QStringLiteral("449"));

        // And forward again as it is read.
        QVERIFY(store.setLastRead(QStringLiteral("7"), QStringLiteral("500")));
    }

    void junkPositionsAreIgnored() {
        ReadStateStore store(kAccount);
        QVERIFY(!store.setLastRead(QStringLiteral("7"), QString()));
        QVERIFY(!store.setLastRead(QStringLiteral("7"), QStringLiteral("abc")));
        QVERIFY(!store.setLastRead(QStringLiteral("7"), QStringLiteral("0")));
        QVERIFY(!store.setLastRead(QString(), QStringLiteral("5")));

        QVERIFY(store.lastRead(QStringLiteral("7")).isEmpty());
    }

    void positionsSurviveARestartInAnOwnerOnlyFile() {
        {
            ReadStateStore store(kAccount);
            store.setLastRead(QStringLiteral("7"), QStringLiteral("900"));
            store.setLastRead(QStringLiteral("8"), QStringLiteral("12"));
            store.save();
        }

        ReadStateStore again(kAccount);
        QCOMPARE(again.lastRead(QStringLiteral("7")), QStringLiteral("900"));
        QCOMPARE(again.lastRead(QStringLiteral("8")), QStringLiteral("12"));

#ifndef Q_OS_WIN
        const QFile::Permissions perms = QFile::permissions(path());
        QVERIFY(perms & QFile::ReadOwner);
        QVERIFY(!(perms & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
#endif
    }

    void anotherAccountSharesNothing() {
        ReadStateStore store(kAccount);
        store.setLastRead(QStringLiteral("7"), QStringLiteral("900"));
        store.save();

        ReadStateStore other(QStringLiteral("FEDCBA9876543210FEDCBA9876543210"));
        QVERIFY(other.lastRead(QStringLiteral("7")).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestReadStateStore)
#include "tst_readstatestore.moc"
