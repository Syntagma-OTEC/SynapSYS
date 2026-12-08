/**
 * @file tst_vaultrotation.cpp
 * @brief Sealing every file again under a new master key (Phase 17c).
 *
 * Real store files (a DM session, a DM history) next to made-up ones in the
 * other shapes the stores keep: an envelope per entry, nested a level down,
 * the GIF favourites' folder, the notes keyring with another account's wrap
 * in it, and an envelope under a key that is not the account's at all.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonObject>
#include <QStandardPaths>
#include <atomic>
#include <functional>
#include <sodium.h>

#include "src/vault/AccountFiles.h"
#include "src/vault/KeyRing.h"
#include "src/vault/LocalVault.h"
#include "src/vault/SealedFiles.h"
#include "src/vault/VaultRotation.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/dm/DmSessionStore.h"
#include "src/crypto/DmRatchet.h"

using synapsys::network::AccountFiles;
using synapsys::network::KeyRing;
using synapsys::network::LocalVault;
using synapsys::network::SealedFiles;
using synapsys::network::VaultRotation;
using synapsys::network::DmHistoryStore;
using synapsys::network::DmSessionStore;

namespace {
    const QString kAccount = QStringLiteral("0F1E2D3C4B5A69788796A5B4C3D2E1F0");
    const QString kOther   = QStringLiteral("11111111111111111111111111111111");
    const QString kPeer    = QStringLiteral("4242");
    const QString kDevice  = QString(32, QLatin1Char('d'));
    const QString kSecret  = QStringLiteral("secret-a");
    const QString kSecret2 = QStringLiteral("secret-b");
    const QString kServer  = QStringLiteral("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");

    QByteArray randomKey() {
        QByteArray k(32, 0);
        randombytes_buf(k.data(), k.size());
        return k;
    }

    synapsys::crypto::DmRatchet::State freshRatchetState() {
        QByteArray spkPriv(crypto_scalarmult_SCALARBYTES, 0), spkPub(crypto_scalarmult_BYTES, 0);
        crypto_box_keypair(reinterpret_cast<unsigned char*>(spkPub.data()),
                           reinterpret_cast<unsigned char*>(spkPriv.data()));
        return synapsys::crypto::DmRatchet::initiator(randomKey(), spkPub);
    }

    QString data(const QString& name) { return AccountFiles::dataDir() + QLatin1Char('/') + name; }

    /** @brief Every envelope in a JSON value, by where it is. */
    void envelopes(const QJsonValue& v, const QString& at, QList<QPair<QString, QJsonObject>>& out) {
        if (v.isObject()) {
            const QJsonObject o = v.toObject();
            if (o.value("nonce").isString() && o.value("cipher").isString()) {
                out.append({ at, o });
                return;
            }
            for (auto it = o.begin(); it != o.end(); ++it) envelopes(it.value(), at + '/' + it.key(), out);
        } else if (v.isArray()) {
            const QJsonArray a = v.toArray();
            for (int i = 0; i < a.size(); ++i) envelopes(a.at(i), at + '/' + QString::number(i), out);
        }
    }
}

class TestVaultRotation : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();

    void everyFileIsSealedAgainAndTheOldKeyIsGone();
    void anOldVaultCopyAndTheOldPasswordOpenNothingWrittenSince();
    void aKillAtAnyFileGoesOnAtTheNextSignIn();
    void aStaleCopyOfTheOldKeyWritesUnderTheNewOne();
    void aCancelledRunLeavesTheRotationRecorded();
    void theBackgroundRunEndsTheRotation();

private:
    /** @brief The account's files, sealed under @p key; the history and session through their stores. */
    void writeFiles(const QByteArray& key);

    /** @brief Checks every file holds only what the new key opens, and what was written. */
    void verifyUnder(const QByteArray& newKey);

    QByteArray notebookKey_;
    QByteArray otherAccountKey_;
    synapsys::crypto::DmRatchet::State ratchet_;
};

void TestVaultRotation::initTestCase() {
    QVERIFY(sodium_init() >= 0);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_vaultrotation"));
    QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
}

void TestVaultRotation::init() {
    LocalVault::eraseAccount(kAccount);
    QFile::remove(data(QStringLiteral("notes_keys.json")));
    KeyRing::forgetKeys();
    notebookKey_ = randomKey();
    otherAccountKey_ = randomKey();
}

void TestVaultRotation::cleanup() {
    VaultRotation::stop();
    DmHistoryStore::closeAll();
    KeyRing::forgetKeys();
}

void TestVaultRotation::writeFiles(const QByteArray& key) {
    ratchet_ = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, kDevice, key, ratchet_);

    DmHistoryStore::MessageRecord record{ kPeer, QStringLiteral("1"), QStringLiteral("kept across the rotation"), 42 };
    record.id = QStringLiteral("m1");
    DmHistoryStore::appendMessage(kAccount, kPeer, key, record);
    DmHistoryStore::closeAll();

    // An envelope per entry, one of them nested, beside a field in the clear.
    QJsonObject nested;
    nested["inner"] = SealedFiles::seal(key, QByteArrayLiteral("second"));
    QJsonObject saved;
    saved["clear"] = 5;
    saved["items"] = QJsonArray{ SealedFiles::seal(key, QByteArrayLiteral("first")), nested };
    SealedFiles::writeJsonAtomically(AccountFiles::accountFile(QStringLiteral("saved_messages_"), kAccount), saved);

    // From before key ids.
    QJsonObject legacy = SealedFiles::seal(key, QByteArrayLiteral("{}"));
    legacy.remove("kid");
    SealedFiles::writeJsonAtomically(AccountFiles::accountFile(QStringLiteral("dm_unread_"), kAccount), legacy);

    // Under a key that is not the account's: not this rotation's to touch.
    SealedFiles::writeJsonAtomically(AccountFiles::accountFile(QStringLiteral("member_notes_"), kAccount),
                                    SealedFiles::seal(notebookKey_, QByteArrayLiteral("notebook")));

    // The GIF favourites' folder.
    SealedFiles::writeJsonAtomically(AccountFiles::accountFolder(QStringLiteral("gifs"), kAccount) + QStringLiteral("/index.json"),
                                    SealedFiles::seal(key, QByteArrayLiteral("[]")));

    // The notes keyring, with another account's wrap beside this one's.
    QJsonObject wraps;
    wraps[kAccount] = SealedFiles::seal(key, notebookKey_);
    wraps[kOther] = SealedFiles::seal(otherAccountKey_, notebookKey_);
    SealedFiles::writeJsonAtomically(data(QStringLiteral("notes_keys.json")), QJsonObject{ { "version", 1 }, { "wraps", wraps } });
}

void TestVaultRotation::verifyUnder(const QByteArray& newKey) {
    // Nothing held: each file opens under the new key alone, or not at all.
    DmHistoryStore::closeAll();
    KeyRing::forgetKeys();

    const QString newId = KeyRing::keyId(newKey);
    const QString notebookId = KeyRing::keyId(notebookKey_);
    const QString otherId = KeyRing::keyId(otherAccountKey_);
    for (const QString& path : AccountFiles::sealedFilesFor(kAccount)) {
        QList<QPair<QString, QJsonObject>> found;
        envelopes(SealedFiles::readJson(path), QString(), found);
        for (const auto& [at, envelope] : found) {
            const QString kid = envelope["kid"].toString();
            if (kid == notebookId || kid == otherId) continue;
            QVERIFY2(kid == newId, qPrintable(path + at));
            QVERIFY(!SealedFiles::open(newKey, envelope).isNull());
        }
    }

    QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDevice, newKey).ratchet.rootKey, ratchet_.rootKey);
    const auto history = DmHistoryStore::load(kAccount, kPeer, newKey);
    QCOMPARE(history.size(), 1);
    QCOMPARE(history.first().plaintext, QStringLiteral("kept across the rotation"));

    // Left as they were: the notebook's envelope, and the other account's wrap.
    QCOMPARE(SealedFiles::open(notebookKey_, SealedFiles::readJson(AccountFiles::accountFile(QStringLiteral("member_notes_"), kAccount))),
             QByteArrayLiteral("notebook"));
    const QJsonObject wraps = SealedFiles::readJson(data(QStringLiteral("notes_keys.json")))["wraps"].toObject();
    QCOMPARE(SealedFiles::open(otherAccountKey_, wraps[kOther].toObject()), notebookKey_);
    QCOMPARE(SealedFiles::open(newKey, wraps[kAccount].toObject()), notebookKey_);
    QCOMPARE(SealedFiles::readJson(AccountFiles::accountFile(QStringLiteral("saved_messages_"), kAccount))["clear"].toInt(), 5);

    DmHistoryStore::closeAll();
}

void TestVaultRotation::everyFileIsSealedAgainAndTheOldKeyIsGone() {
    const QByteArray oldKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    writeFiles(oldKey);

    const auto made = LocalVault::beginRotation(kAccount, oldKey, kSecret2, true);
    const QList<QByteArray> oldKeys = LocalVault::oldKeysFor(kAccount, made.newKey);
    QCOMPARE(oldKeys, QList<QByteArray>{ oldKey });
    KeyRing::holdKeys(made.newKey, oldKeys);

    // Usable before anything is sealed again: the file names the old key.
    QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDevice, made.newKey).ratchet.rootKey, ratchet_.rootKey);
    DmSessionStore::closeAll();

    const std::atomic<bool> cancel{ false };
    QVERIFY(VaultRotation::resealAll(kAccount, made.newKey, oldKeys, cancel));

    QVERIFY(!LocalVault::rotationInProgress(kAccount));
    QVERIFY(LocalVault::unlock(kAccount, kSecret2, kServer).oldKeys.isEmpty());
    verifyUnder(made.newKey);
}

void TestVaultRotation::anOldVaultCopyAndTheOldPasswordOpenNothingWrittenSince() {
    const QByteArray oldKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    writeFiles(oldKey);

    // Someone copies the vault and learns the password.
    const QString vaultPath = AccountFiles::accountFile(QStringLiteral("dm_vault_"), kAccount);
    const QJsonObject copy = SealedFiles::readJson(vaultPath);

    const auto made = LocalVault::beginRotation(kAccount, oldKey, kSecret2, true);
    KeyRing::holdKeys(made.newKey, { oldKey });
    const std::atomic<bool> cancel{ false };
    QVERIFY(VaultRotation::resealAll(kAccount, made.newKey, { oldKey }, cancel));
    KeyRing::forgetKeys();

    // The old copy and the old password open the old key, and that key opens
    // none of the files as they are now.
    SealedFiles::writeJsonAtomically(vaultPath, copy);
    const auto opened = LocalVault::unlock(kAccount, kSecret, kServer);
    QCOMPARE(opened.reset, false);
    QCOMPARE(opened.masterKey, oldKey);
    QVERIFY(opened.oldKeys.isEmpty());

    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmSessionStore::load(kAccount, kPeer, kDevice, oldKey));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmHistoryStore::load(kAccount, kPeer, oldKey));
    const QJsonObject wraps = SealedFiles::readJson(data(QStringLiteral("notes_keys.json")))["wraps"].toObject();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, SealedFiles::open(oldKey, wraps[kAccount].toObject()));
}

void TestVaultRotation::aKillAtAnyFileGoesOnAtTheNextSignIn() {
    // Killed after 0, 1, 2 ... files: nothing is lost, and the next sign-in finishes it.
    for (int sealedBeforeKill = 0;; ++sealedBeforeKill) {
        LocalVault::eraseAccount(kAccount);
        QFile::remove(data(QStringLiteral("notes_keys.json")));
        KeyRing::forgetKeys();

        const QByteArray oldKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
        writeFiles(oldKey);
        const auto made = LocalVault::beginRotation(kAccount, oldKey, kSecret2, true);

        const QStringList files = AccountFiles::sealedFilesFor(kAccount);
        for (int i = 0; i < sealedBeforeKill && i < files.size(); ++i)
            SealedFiles::resealFile(files.at(i), made.newKey, { oldKey });

        // The process is gone, and with it every key it held.
        DmHistoryStore::closeAll();
        KeyRing::forgetKeys();

        const auto opened = LocalVault::unlock(kAccount, kSecret2, kServer);
        QCOMPARE(opened.masterKey, made.newKey);
        QCOMPARE(opened.oldKeys, QList<QByteArray>{ oldKey });
        KeyRing::holdKeys(opened.masterKey, opened.oldKeys);

        const std::atomic<bool> cancel{ false };
        QVERIFY(VaultRotation::resealAll(kAccount, opened.masterKey, opened.oldKeys, cancel));
        verifyUnder(made.newKey);
        if (QTest::currentTestFailed()) return;

        if (sealedBeforeKill >= files.size()) break;
    }
}

void TestVaultRotation::aStaleCopyOfTheOldKeyWritesUnderTheNewOne() {
    const QByteArray oldKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    writeFiles(oldKey);

    const auto made = LocalVault::beginRotation(kAccount, oldKey, kSecret2, true);
    KeyRing::holdKeys(made.newKey, { oldKey });
    const std::atomic<bool> cancel{ false };
    QVERIFY(VaultRotation::resealAll(kAccount, made.newKey, { oldKey }, cancel));

    // A worker that copied the old key before the switch writes after the
    // rotation ended: under the new key, which is all that will open it.
    ratchet_ = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, kDevice, oldKey, ratchet_);
    DmSessionStore::closeAll();
    QCOMPARE(SealedFiles::readJson(AccountFiles::deviceFile(QStringLiteral("dm_session_"), kAccount, kPeer, kDevice))["kid"].toString(),
             KeyRing::keyId(made.newKey));
    verifyUnder(made.newKey);
}

void TestVaultRotation::aCancelledRunLeavesTheRotationRecorded() {
    const QByteArray oldKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    writeFiles(oldKey);
    const auto made = LocalVault::beginRotation(kAccount, oldKey, kSecret2, true);

    const std::atomic<bool> cancel{ true };
    QVERIFY(!VaultRotation::resealAll(kAccount, made.newKey, { oldKey }, cancel));
    QVERIFY(LocalVault::rotationInProgress(kAccount));
    QCOMPARE(LocalVault::oldKeysFor(kAccount, made.newKey), QList<QByteArray>{ oldKey });
}

void TestVaultRotation::theBackgroundRunEndsTheRotation() {
    const QByteArray oldKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    writeFiles(oldKey);
    const auto made = LocalVault::beginRotation(kAccount, oldKey, kSecret2, true);
    KeyRing::holdKeys(made.newKey, { oldKey });

    // Stopped at once, then started again: the second run finishes it.
    VaultRotation::start(kAccount, made.newKey, { oldKey });
    VaultRotation::stop();
    QVERIFY(!VaultRotation::running());

    VaultRotation::start(kAccount, made.newKey, { oldKey });
    QTRY_VERIFY_WITH_TIMEOUT(!VaultRotation::running(), 20000);
    QVERIFY(!LocalVault::rotationInProgress(kAccount));
    verifyUnder(made.newKey);
}

QTEST_GUILESS_MAIN(TestVaultRotation)
#include "tst_vaultrotation.moc"
