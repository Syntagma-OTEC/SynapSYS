/**
 * @file tst_deviceremoval.cpp
 * @brief A device the server calls removed (17d-1 review C2): erased only on a newer list signed
 *        by the account's key without it, moved aside into quarantine otherwise.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <sodium.h>

#include "src/controllers/devices/DeviceRemoval.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"

namespace devremoval = synapsys::controller::devremoval;
using Verdict = devremoval::Verdict;
using synapsys::network::DeviceList;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;

namespace {
    const QString kAccount = QStringLiteral("D1D2D3D4D5D6D7D8D9DADBDCDDDEDFE0");
    const QString kSelf = QString(32, QLatin1Char('5'));
    const QString kOther = QString(32, QLatin1Char('a'));
    const QString kThird = QString(32, QLatin1Char('c'));

    DeviceList listOf(quint32 version, QStringList ids) {
        DeviceList l;
        l.version = version;
        ids.sort();
        l.ids = ids;
        return l;
    }

    void touch(const QString& name) {
        const QString path = AccountFiles::dataDir() + QLatin1Char('/') + name;
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("{}");
    }

    bool there(const QString& name) { return QFile::exists(AccountFiles::dataDir() + QLatin1Char('/') + name); }
}

class TestDeviceRemoval : public QObject {
    Q_OBJECT

    /** @brief The account's files as a device keeps them, and one of another account. */
    void makeFiles() {
        touch(QStringLiteral("dm_vault_%1.json").arg(kAccount));
        touch(QStringLiteral("dm_device_%1.json").arg(kAccount));
        touch(QStringLiteral("dm_identity_%1.json").arg(kAccount));
        touch(QStringLiteral("dm_peers_%1.json").arg(kAccount));
        touch(QStringLiteral("dm_account_keys_%1.json").arg(kAccount));
        touch(QStringLiteral("dm_history_%1_7.json").arg(kAccount));
        touch(QStringLiteral("dm_session_%1_7_%2.json").arg(kAccount, kOther));
        touch(QStringLiteral("read_state_%1.json").arg(kAccount));
        touch(QStringLiteral("gifs/%1/index.json").arg(kAccount));
        touch(QStringLiteral("attachments/dm/%1/x.bin").arg(kAccount));
        touch(QStringLiteral("dm_identity_E1E2E3E4E5E6E7E8E9EAEBECEDEEEFF0.json"));
    }

private slots:
    void initTestCase() {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_deviceremoval"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        QDir(AccountFiles::dataDir()).removeRecursively();
        QDir().mkpath(AccountFiles::dataDir());
    }

    void cleanupTestCase() { QDir(AccountFiles::dataDir()).removeRecursively(); }

    void decisions_data() {
        QTest::addColumn<bool>("wasListed");
        QTest::addColumn<quint32>("since");
        QTest::addColumn<bool>("hasFresh");
        QTest::addColumn<quint32>("freshVersion");
        QTest::addColumn<bool>("freshHasSelf");
        QTest::addColumn<bool>("verifies");
        QTest::addColumn<int>("verdict");

        // Removed by the account's key: newer, signed, without this device.
        QTest::newRow("newer, signed, without") << true << 3u << true << 4u << false << true << int(Verdict::Erase);
        QTest::newRow("much newer")             << true << 3u << true << 9u << false << true << int(Verdict::Erase);

        // Anything less moves the files aside.
        QTest::newRow("signed by another key")  << true << 3u << true << 4u << false << false << int(Verdict::Quarantine);
        QTest::newRow("no list fetched")        << true << 3u << false << 0u << false << false << int(Verdict::Quarantine);
        QTest::newRow("same version replayed")  << true << 3u << true << 3u << false << true << int(Verdict::Quarantine);
        QTest::newRow("older version")          << true << 3u << true << 2u << false << true << int(Verdict::Quarantine);

        // Still on it: the server is wrong, nothing happens.
        QTest::newRow("still listed")           << true << 3u << true << 5u << true << true << int(Verdict::NotRemoved);

        // Never on a list here: a new device, to be linked.
        QTest::newRow("never listed")           << false << 0u << true << 4u << false << true << int(Verdict::NewDevice);
        QTest::newRow("never listed, no list")  << false << 0u << false << 0u << false << false << int(Verdict::NewDevice);
    }

    void decisions() {
        QFETCH(bool, wasListed);
        QFETCH(quint32, since);
        QFETCH(bool, hasFresh);
        QFETCH(quint32, freshVersion);
        QFETCH(bool, freshHasSelf);
        QFETCH(bool, verifies);
        QFETCH(int, verdict);

        std::optional<DeviceList> fresh;
        if (hasFresh) fresh = listOf(freshVersion, freshHasSelf ? QStringList{ kSelf, kOther } : QStringList{ kOther, kThird });
        const std::optional<quint32> last = wasListed ? std::optional<quint32>(since) : std::nullopt;
        QCOMPARE(int(devremoval::decide(kSelf, last, fresh, verifies)), verdict);
    }

    void theVersionToCompareIsTheLastListWithThisDevice() {
        QVERIFY(!devremoval::versionWithSelf(std::nullopt, kSelf));
        QVERIFY(!devremoval::versionWithSelf(listOf(4, { kOther }), kSelf));
        QCOMPARE(*devremoval::versionWithSelf(listOf(4, { kSelf, kOther }), kSelf), 4u);
    }

    void eraseKeepsTheVaultAndThisDevice() {
        makeFiles();
        QVERIFY(LocalVault::eraseKeepingVault(kAccount) > 0);

        QVERIFY(there(QStringLiteral("dm_vault_%1.json").arg(kAccount)));
        QVERIFY(there(QStringLiteral("dm_device_%1.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("dm_identity_%1.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("dm_peers_%1.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("dm_history_%1_7.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("dm_session_%1_7_%2.json").arg(kAccount, kOther)));
        QVERIFY(!there(QStringLiteral("read_state_%1.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("gifs/%1").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("attachments/dm/%1").arg(kAccount)));

        // Another account's are not touched.
        QVERIFY(there(QStringLiteral("dm_identity_E1E2E3E4E5E6E7E8E9EAEBECEDEEEFF0.json")));
    }

    void quarantineMovesAsideAndDeletesNothing() {
        makeFiles();
        QVERIFY(LocalVault::quarantine(kAccount) > 0);

        // Gone from where the app reads them; the vault and this device stay.
        QVERIFY(there(QStringLiteral("dm_vault_%1.json").arg(kAccount)));
        QVERIFY(there(QStringLiteral("dm_device_%1.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("dm_identity_%1.json").arg(kAccount)));
        QVERIFY(!there(QStringLiteral("gifs/%1").arg(kAccount)));
        QVERIFY(there(QStringLiteral("dm_identity_E1E2E3E4E5E6E7E8E9EAEBECEDEEEFF0.json")));

        // All of it in one folder next to the vault.
        const QDir quarantine(AccountFiles::dataDir() + QStringLiteral("/quarantine"));
        const QStringList folders = quarantine.entryList({ kAccount + QStringLiteral("-*") }, QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(folders.size(), 1);
        const QDir moved(quarantine.absoluteFilePath(folders.first()));
        QVERIFY(moved.exists(QStringLiteral("dm_identity_%1.json").arg(kAccount)));
        QVERIFY(moved.exists(QStringLiteral("dm_peers_%1.json").arg(kAccount)));
        QVERIFY(moved.exists(QStringLiteral("dm_history_%1_7.json").arg(kAccount)));
        QVERIFY(moved.exists(QStringLiteral("gifs-%1/index.json").arg(kAccount)));
        QVERIFY(moved.exists(QStringLiteral("dm-%1/x.bin").arg(kAccount)));
        QVERIFY(!moved.exists(QStringLiteral("dm_vault_%1.json").arg(kAccount)));
    }
};

QTEST_GUILESS_MAIN(TestDeviceRemoval)
#include "tst_deviceremoval.moc"
