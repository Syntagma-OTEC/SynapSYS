#include <QtTest>

#include "src/network/LocalVault.h"
#include "src/network/ReadStateStore.h"

using synapsys::network::LocalVault;
using synapsys::network::ReadStateStore;

class TestReadStateStore : public QObject {
    Q_OBJECT

    const QString kAccount = QStringLiteral("0123456789ABCDEF0123456789ABCDEF");

    QString path() const { return LocalVault::dataDir() + "/read_state_" + kAccount + ".json"; }

private slots:
    void initTestCase() {
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_readstatestore"));
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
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

        const QFile::Permissions perms = QFile::permissions(path());
        QVERIFY(perms & QFile::ReadOwner);
        QVERIFY(!(perms & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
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
