/**
 * @file tst_dmconversationstate.cpp
 * @brief Ratchets per device, agreements per conversation, and the sessions from before linked
 *        devices dropped with their agreement kept.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <sodium.h>

#include "src/store/dm/DmConversationState.h"
#include "src/store/dm/DmSessionStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/vault/SealedFiles.h"
#include "src/crypto/DmRatchet.h"

using synapsys::network::DmConversationState;
using synapsys::network::DmSessionStore;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;
using synapsys::network::SealedFiles;

namespace {
    const QString kAccount = QStringLiteral("00112233445566778899AABBCCDDEE02");
    const QString kPeer = QStringLiteral("8301");
    const QString kDevA = QString(32, QLatin1Char('a'));
    const QString kDevB = QString(32, QLatin1Char('b'));

    QByteArray randomKey() {
        QByteArray k(32, '\0');
        randombytes_buf(k.data(), 32);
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

    /** @brief A session file as a client before protocol 54 wrote it. */
    void writeLegacySession(const QString& peer, const QByteArray& key, bool keepOut, bool keepIn, const QString& agreed) {
        QJsonObject plainObj;
        plainObj["ratchet"] = synapsys::crypto::DmRatchet::toJson(freshRatchetState());
        plainObj["keepOut"] = keepOut;
        plainObj["keepIn"] = keepIn;
        if (!agreed.isEmpty()) plainObj["agreed"] = agreed;
        QJsonObject obj = SealedFiles::seal(key, QJsonDocument(plainObj).toJson(QJsonDocument::Compact));
        obj["v"] = 2;
        SealedFiles::writeJsonAtomically(AccountFiles::accountFile(QStringLiteral("dm_session_"), kAccount, peer), obj);
    }
}

class TestDmConversationState : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_dmconversationstate"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        DmSessionStore::closeAll();
        LocalVault::eraseAccount(kAccount);
    }

    void cleanupTestCase() { init(); }

    void oneRatchetPerDevice() {
        const QByteArray key = randomKey();
        const auto a = freshRatchetState(), b = freshRatchetState();
        DmSessionStore::store(kAccount, kPeer, kDevA, key, a);
        DmSessionStore::store(kAccount, kPeer, kDevB, key, b);

        QVERIFY(DmSessionStore::exists(kAccount, kPeer, kDevA));
        QVERIFY(DmSessionStore::existsAny(kAccount, kPeer));
        QVERIFY(!DmSessionStore::existsAny(kAccount, QStringLiteral("9")));
        QCOMPARE(DmSessionStore::devices(kAccount, kPeer), QStringList({ kDevA, kDevB }));
        QCOMPARE(DmSessionStore::peers(kAccount), QStringList({ kPeer }));

        DmSessionStore::closeAll();
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDevA, key).ratchet.rootKey, a.rootKey);
        QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDevB, key).ratchet.rootKey, b.rootKey);

        QVERIFY(QFile::exists(AccountFiles::dataDir() + QStringLiteral("/dm_session_%1_%2_%3.json").arg(kAccount, kPeer, kDevA)));

        // A removed device goes alone; the conversation's end takes all.
        DmSessionStore::remove(kAccount, kPeer, kDevA);
        QCOMPARE(DmSessionStore::devices(kAccount, kPeer), QStringList({ kDevB }));
        DmSessionStore::removeAll(kAccount, kPeer);
        QVERIFY(!DmSessionStore::existsAny(kAccount, kPeer));
        QVERIFY(DmSessionStore::peers(kAccount).isEmpty());
    }

    void malformedIdsNameNoFile() {
        const QByteArray key = randomKey();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,
            DmSessionStore::store(kAccount, kPeer, QStringLiteral("AAAA"), key, freshRatchetState()));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,
            DmSessionStore::store(kAccount, kPeer, kDevA.toUpper(), key, freshRatchetState()));
        QVERIFY(!DmSessionStore::exists(kAccount, kPeer, QStringLiteral("../x")));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmSessionStore::load(kAccount, kPeer, QString(), key));
    }

    void theAgreementIsPerConversation() {
        const QByteArray key = randomKey();
        QVERIFY(!DmConversationState::exists(kAccount, kPeer));

        // Nothing stored: history kept both ways.
        DmConversationState::State s = DmConversationState::load(kAccount, kPeer, key);
        QVERIFY(s.keepOutgoing && s.keepIncoming && s.agreedMode.isEmpty() && !s.ephemeral());

        s.keepOutgoing = false;
        s.agreedMode = QStringLiteral("off");
        DmConversationState::store(kAccount, kPeer, key, s);
        QVERIFY(DmConversationState::exists(kAccount, kPeer));
        QCOMPARE(DmConversationState::peers(kAccount), QStringList({ kPeer }));

        const DmConversationState::State back = DmConversationState::load(kAccount, kPeer, key);
        QCOMPARE(back.keepOutgoing, false);
        QCOMPARE(back.keepIncoming, true);
        QCOMPARE(back.agreedMode, QStringLiteral("off"));
        QVERIFY(back.ephemeral());

        // Sealed: another key opens nothing, and nothing is in the clear.
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmConversationState::load(kAccount, kPeer, randomKey()));
        QFile f(AccountFiles::dataDir() + QStringLiteral("/dm_conv_%1_%2.json").arg(kAccount, kPeer));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains("keepOut"));
        f.close();

        // Device sessions come and go; the agreement stays.
        DmSessionStore::store(kAccount, kPeer, kDevA, key, freshRatchetState());
        DmSessionStore::removeAll(kAccount, kPeer);
        QCOMPARE(DmConversationState::load(kAccount, kPeer, key).agreedMode, QStringLiteral("off"));

        DmConversationState::remove(kAccount, kPeer);
        QVERIFY(!DmConversationState::exists(kAccount, kPeer));
        QCOMPARE(DmConversationState::State::withHistory(false).ephemeral(), true);
    }

    void purgeAndSetAsideCoverTheNewFiles() {
        const QByteArray key = randomKey();
        DmConversationState::store(kAccount, kPeer, key, DmConversationState::State{});
        DmSessionStore::store(kAccount, kPeer, kDevA, key, freshRatchetState());
        DmSessionStore::closeAll();

        QCOMPARE(LocalVault::setAside(kAccount), 2);
        QVERIFY(!DmConversationState::exists(kAccount, kPeer));
        QVERIFY(!DmSessionStore::existsAny(kAccount, kPeer));

        // What was set aside goes with a purge.
        LocalVault::purge(kAccount);
        QVERIFY(QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("*%1*").arg(kAccount) }, QDir::Files).isEmpty());
    }

    void legacySessionsAreDroppedAndTheirAgreementKept() {
        const QByteArray key = randomKey();
        writeLegacySession(QStringLiteral("11"), key, false, true, QStringLiteral("off"));
        writeLegacySession(QStringLiteral("12"), key, true, true, QString());
        writeLegacySession(QStringLiteral("13"), randomKey(), false, false, QString());   // does not open
        writeLegacySession(QStringLiteral("14"), key, false, false, QString());

        // One that already has an agreement keeps it.
        DmConversationState::store(kAccount, QStringLiteral("14"), key, DmConversationState::State{});

        // A current session is not touched.
        DmSessionStore::store(kAccount, kPeer, kDevA, key, freshRatchetState());

        // Old files are not sessions of protocol 54.
        QVERIFY(!DmSessionStore::peers(kAccount).contains(QStringLiteral("11")));

        QCOMPARE(DmConversationState::adoptLegacySessions(kAccount, key), 4);
        QCOMPARE(DmConversationState::adoptLegacySessions(kAccount, key), 0);

        const DmConversationState::State s11 = DmConversationState::load(kAccount, QStringLiteral("11"), key);
        QVERIFY(!s11.keepOutgoing && s11.keepIncoming);
        QCOMPARE(s11.agreedMode, QStringLiteral("off"));
        QVERIFY(!DmConversationState::load(kAccount, QStringLiteral("12"), key).ephemeral());
        QVERIFY(!DmConversationState::exists(kAccount, QStringLiteral("13")));
        QVERIFY(!DmConversationState::load(kAccount, QStringLiteral("14"), key).ephemeral());

        for (const QString& peer : QStringList{ "11", "12", "13", "14" })
            QVERIFY(!QFile::exists(AccountFiles::accountFile(QStringLiteral("dm_session_"), kAccount, peer)));
        QVERIFY(DmSessionStore::exists(kAccount, kPeer, kDevA));
    }

    void withoutAKeyTheyAreOnlyDropped() {
        writeLegacySession(QStringLiteral("21"), randomKey(), false, false, QString());
        QCOMPARE(DmConversationState::adoptLegacySessions(kAccount, QByteArray()), 1);
        QVERIFY(!DmConversationState::exists(kAccount, QStringLiteral("21")));
    }
};

QTEST_MAIN(TestDmConversationState)
#include "tst_dmconversationstate.moc"
