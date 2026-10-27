/**
 * @file tst_dmsessioncache.cpp
 * @brief A DM session kept open for the login: seen at once, written behind, never brought back after it is gone.
 */

#include <QtTest>
#include <QSignalSpy>
#include <sodium.h>

#include "src/network/DmSessionStore.h"
#include "src/network/LocalVault.h"
#include "src/utils/DmRatchet.h"

using synapsys::network::DmSessionStore;
using synapsys::network::LocalVault;

namespace {
    const QString kAccount = QStringLiteral("00112233445566778899AABBCCDDEE01");
    const QString kPeer = QStringLiteral("8301");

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
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() { wipe(); }
    void cleanupTestCase() { wipe(); }

    void aLaterWriteIsSeenAtOnceAndReachesTheDisk() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, key, freshRatchetState(), false);

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, key);
        s.agreedMode = QStringLiteral("off");
        DmSessionStore::storeLater(kAccount, kPeer, key, s);

        // In memory straight away; the file may still be the old one.
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, key).agreedMode, QStringLiteral("off"));

        QVERIFY(waitDurable(this));
        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, key).agreedMode, QStringLiteral("off"));
    }

    void aBurstIsWrittenOutBeforeTheLoginEnds() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, key, freshRatchetState(), false);

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, key);
        for (int i = 0; i < 50; ++i) {
            s.agreedMode = QString::number(i);
            DmSessionStore::storeLater(kAccount, kPeer, key, s);
        }

        // As at a logout: written, then dropped, and read back as the last one left it.
        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, key).agreedMode, QStringLiteral("49"));
    }

    void aWriteStillWaitingNeverBringsBackAConversationThatEnded() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, key, freshRatchetState(), false);

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, key);
        s.agreedMode = QStringLiteral("on");
        DmSessionStore::storeLater(kAccount, kPeer, key, s);
        DmSessionStore::remove(kAccount, kPeer);

        QVERIFY(waitDurable(this));
        QTest::qWait(700);
        QVERIFY(!DmSessionStore::exists(kAccount, kPeer));
        QVERIFY_THROWS_EXCEPTION(std::exception, DmSessionStore::load(kAccount, kPeer, key));
    }

    void aSentStepIsOnDiskWhenStoreReturns() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, key, freshRatchetState(), false);

        DmSessionStore::Session s = DmSessionStore::load(kAccount, kPeer, key);
        s.agreedMode = QStringLiteral("later");
        DmSessionStore::storeLater(kAccount, kPeer, key, s);

        // The newer, written at once, is not undone by the older still waiting.
        s.agreedMode = QStringLiteral("now");
        DmSessionStore::store(kAccount, kPeer, key, s);
        QTest::qWait(700);
        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, key).agreedMode, QStringLiteral("now"));
    }

    void aSessionOpenWithOneKeyIsNotHandedToAnother() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, key, freshRatchetState(), false);
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, key).keepIncoming, true);
        QVERIFY_THROWS_EXCEPTION(std::exception, DmSessionStore::load(kAccount, kPeer, randomKey()));
    }

    void aFileGoneFromDiskIsGoneFromMemoryToo() {
        const QByteArray key = randomKey();
        DmSessionStore::store(kAccount, kPeer, key, freshRatchetState(), false);
        QVERIFY(DmSessionStore::load(kAccount, kPeer, key).ratchet.isValid());

        // Erased behind its back, as an account erase does.
        LocalVault::purge(kAccount);
        QVERIFY_THROWS_EXCEPTION(std::exception, DmSessionStore::load(kAccount, kPeer, key));
        QVERIFY(!DmSessionStore::exists(kAccount, kPeer));
    }
};

QTEST_MAIN(TestDmSessionCache)
#include "tst_dmsessioncache.moc"
