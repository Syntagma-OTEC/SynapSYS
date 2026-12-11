#include <QtTest>
#include <sodium.h>

#include "src/store/dm/DmSessionStore.h"
#include "src/store/DmUnreadStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/crypto/DmRatchet.h"

using synapsys::network::DmSessionStore;
using synapsys::network::DmUnreadStore;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;

class TestDmUnreadStore : public QObject {
    Q_OBJECT

    const QString kAccount = QStringLiteral("00112233445566778899AABBCCDDEEFF");

    static QByteArray randomKey() {
        QByteArray k(32, '\0');
        randombytes_buf(k.data(), static_cast<size_t>(k.size()));
        return k;
    }

    static synapsys::crypto::DmRatchet::State freshRatchetState() {
        QByteArray secret(32, '\0');
        randombytes_buf(secret.data(), 32);

        QByteArray spkPub(crypto_scalarmult_BYTES, '\0'), spkPriv(crypto_scalarmult_SCALARBYTES, '\0');
        randombytes_buf(spkPriv.data(), static_cast<size_t>(spkPriv.size()));
        crypto_scalarmult_base(reinterpret_cast<unsigned char*>(spkPub.data()),
                               reinterpret_cast<const unsigned char*>(spkPriv.constData()));

        return synapsys::crypto::DmRatchet::initiator(secret, spkPub);
    }

    QString unreadPath() const { return AccountFiles::dataDir() + "/dm_unread_" + kAccount + ".json"; }

    void wipe() { LocalVault::purge(kAccount); }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_dmunreadstore"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() { wipe(); }
    void cleanupTestCase() { wipe(); }

    void countsSurviveARestart() {
        const QByteArray key = randomKey();
        DmUnreadStore::save(kAccount, key, { {"11", 3}, {"12", 0}, {"13", 120} });

        const QHash<QString, int> back = DmUnreadStore::load(kAccount, key);
        QCOMPARE(back.value("11"), 3);
        QCOMPARE(back.value("13"), 120);
        QVERIFY(!back.contains("12"));
    }

    void theFileIsSealedAndOwnerOnly() {
        const QByteArray key = randomKey();
        DmUnreadStore::save(kAccount, key, { {"424242", 7} });

        QFile f(unreadPath());
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray raw = f.readAll();
        QVERIFY2(!raw.contains("424242"), "a peer id is readable on disk");

#ifndef Q_OS_WIN
        const QFile::Permissions perms = QFile::permissions(unreadPath());
        QVERIFY(!(perms & (QFile::ReadGroup | QFile::ReadOther | QFile::WriteGroup | QFile::WriteOther)));
#endif

        QVERIFY(DmUnreadStore::load(kAccount, randomKey()).isEmpty());
        QVERIFY(DmUnreadStore::load(kAccount, QByteArray()).isEmpty());
    }

    void purgingTheAccountRemovesTheCounts() {
        DmUnreadStore::save(kAccount, randomKey(), { {"11", 1} });
        QVERIFY(QFile::exists(unreadPath()));

        LocalVault::purge(kAccount);
        QVERIFY2(!QFile::exists(unreadPath()), "the counts outlived the account's other local data");
    }

    void storedSessionsAreListedByPeer() {
        const QByteArray key = randomKey();
        QVERIFY(DmSessionStore::peers(kAccount).isEmpty());

        DmSessionStore::store(kAccount, QStringLiteral("555"), QString(32, QLatin1Char('a')), key, freshRatchetState());
        DmSessionStore::store(kAccount, QStringLiteral("777"), QString(32, QLatin1Char('a')), key, freshRatchetState());
        DmSessionStore::store(kAccount, QStringLiteral("777"), QString(32, QLatin1Char('b')), key, freshRatchetState());

        QStringList peers = DmSessionStore::peers(kAccount);
        peers.sort();
        QCOMPARE(peers, (QStringList{ "555", "777" }));
        QVERIFY(DmSessionStore::peers(QStringLiteral("FFEEDDCCBBAA99887766554433221100")).isEmpty());
    }

    // 17g-2a: counts by a linked server's person's store key too.
    void aRemotePeerIsCounted() {
        wipe();
        const QByteArray key = randomKey();
        const QString remote = QStringLiteral("r") + QString(32, QLatin1Char('d')) + QStringLiteral("-11");
        DmUnreadStore::save(kAccount, key, { {remote, 4}, {"11", 2} });
        const QHash<QString, int> back = DmUnreadStore::load(kAccount, key);
        QCOMPARE(back.value(remote), 4);
        QCOMPARE(back.value("11"), 2);
        wipe();
    }
};

QTEST_GUILESS_MAIN(TestDmUnreadStore)
#include "tst_dmunreadstore.moc"
