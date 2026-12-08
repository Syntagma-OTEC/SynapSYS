/**
 * @file tst_dmsessioncache.cpp
 * @brief A DM session kept open for the login: seen at once, written behind, never brought back after it is gone.
 */

#include <QtTest>
#include <QSignalSpy>
#include <sodium.h>

#include "src/store/dm/DmSessionStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/crypto/DmRatchet.h"

using synapsys::network::DmSessionStore;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;

namespace {
    const QString kAccount = QStringLiteral("00112233445566778899AABBCCDDEE01");
    const QString kPeer = QStringLiteral("8301");
    const QString kDev = QString(32, QLatin1Char('a'));

    QByteArray randomKey() {
        QByteArray k(32, '\0');
        randombytes_buf(k.data(), static_cast<size_t>(k.size()));
        return k;
    }

    synapsys::crypto::DmRatchet::State freshRatchetState() {
        QByteArray secret(32, '\0');
        randombytes_buf(secret.data(), 32);

        QByteArray spkPub(crypto_scalarmult_BYTES, '\0'), spkPriv(crypto_scalarmult_SCALARBYTES, '\0');
        randombytes_buf(spkPriv.data(), static_cast<size_t>(spkPriv.size()));
        crypto_scalarmult_base(reinterpret_cast<unsigned char*>(spkPub.data()),
                               reinterpret_cast<const unsigned char*>(spkPriv.constData()));

        return synapsys::crypto::DmRatchet::initiator(secret, spkPub);
    }

    /** @brief Waits for the writer thread, through the same call the mailbox acknowledgement waits on. */
    bool waitDurable(QObject* context) {
        bool called = false, ok = false;
        DmSessionStore::whenDurable(context, [&](bool good) { called = true; ok = good; });
        for (int waited = 0; !called && waited < 5000; waited += 10) QTest::qWait(10);
        return called && ok;
    }
}

class TestDmSessionCache : public QObject {
    Q_OBJECT

    void wipe() {
        DmSessionStore::closeAll();
        LocalVault::purge(kAccount);
    }

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_dmsessioncache"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() { wipe(); }
    void cleanupTestCase() { wipe(); }

    void aLaterWriteIsSeenAtOnceAndReachesTheDisk() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, kDev, key, freshRatchetState());

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, kDev, key);
        s.ratchet.sendCount = 41;
        DmSessionStore::storeLater(kAccount, kPeer, kDev, key, s);

        // In memory straight away; the file may still be the old one.
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDev, key).ratchet.sendCount, 41u);

        QVERIFY(waitDurable(this));
        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDev, key).ratchet.sendCount, 41u);
    }

    void aBurstIsWrittenOutBeforeTheLoginEnds() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, kDev, key, freshRatchetState());

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, kDev, key);
        for (int i = 0; i < 50; ++i) {
            s.ratchet.sendCount = static_cast<quint32>(i);
            DmSessionStore::storeLater(kAccount, kPeer, kDev, key, s);
        }

        // As at a logout: written, then dropped, and read back as the last one left it.
        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDev, key).ratchet.sendCount, 49u);
    }

    void aWriteStillWaitingNeverBringsBackAConversationThatEnded() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, kDev, key, freshRatchetState());

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, kDev, key);
        s.ratchet.sendCount = 7;
        DmSessionStore::storeLater(kAccount, kPeer, kDev, key, s);
        DmSessionStore::remove(kAccount, kPeer, kDev);

        QVERIFY(waitDurable(this));
        QTest::qWait(700);
        QVERIFY(!DmSessionStore::exists(kAccount, kPeer, kDev));
        QVERIFY_THROWS_EXCEPTION(std::exception, DmSessionStore::load(kAccount, kPeer, kDev, key));
    }

    void aSentStepIsOnDiskWhenStoreReturns() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, kDev, key, freshRatchetState());

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, kDev, key);
        s.ratchet.sendCount = 1;
        DmSessionStore::storeLater(kAccount, kPeer, kDev, key, s);

        // The newer, written at once, is not undone by the older still waiting.
        s.ratchet.sendCount = 2;
        DmSessionStore::store(kAccount, kPeer, kDev, key, s);
        QTest::qWait(700);
        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDev, key).ratchet.sendCount, 2u);
    }

    void aSessionOpenWithOneKeyIsNotHandedToAnother() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, kDev, key, freshRatchetState());
        QVERIFY(DmSessionStore::load(kAccount, kPeer, kDev, key).ratchet.isValid());
        QVERIFY_THROWS_EXCEPTION(std::exception, DmSessionStore::load(kAccount, kPeer, kDev, randomKey()));
    }

    void aFileGoneFromDiskIsGoneFromMemoryToo() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, kDev, key, freshRatchetState());
        QVERIFY(DmSessionStore::load(kAccount, kPeer, kDev, key).ratchet.isValid());

        // Erased behind its back, as an account erase does.
        LocalVault::purge(kAccount);
        QVERIFY_THROWS_EXCEPTION(std::exception, DmSessionStore::load(kAccount, kPeer, kDev, key));
        QVERIFY(!DmSessionStore::exists(kAccount, kPeer, kDev));
    }
};

QTEST_MAIN(TestDmSessionCache)
#include "tst_dmsessioncache.moc"
