/**
 * @file tst_localvault.cpp
 * @brief The master key, its wraps, and the stores sealed under it.
 *
 * passwordChangeKeepsStoresReadable goes end to end through a real
 * DmSessionStore file: a password change replaces the master key and must
 * leave every store readable while the files are sealed again. The sealing
 * itself is tst_vaultrotation's.
 *
 * Argon2id costs up to a second per derivation (the password's wrap is at the
 * MODERATE setting), and unlock() does one per attempt, so these cases are
 * slower than the rest of the suite.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <stdexcept>
#include <sodium.h>

#include "src/utils/LoginCredential.h"
#include "src/network/LocalVault.h"
#include "src/network/KnownAccounts.h"
#include "src/network/DmIdentityService.h"
#include "src/network/DmSessionStore.h"
#include "src/utils/DmRatchet.h"
#include "src/utils/AppLockSettings.h"

using synapsys::network::LocalVault;
using synapsys::network::KnownAccounts;
using synapsys::network::DmIdentityService;
using synapsys::network::DmSessionStore;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F90");
    const QString kPeer    = QStringLiteral("7007");
    const QString kDevice  = QString(32, QLatin1Char('d'));
    const QString kSecret  = QStringLiteral("secret-a");
    const QString kSecret2 = QStringLiteral("secret-b");
    const QString kSecret3 = QStringLiteral("secret-c");
    const QString kServer  = QStringLiteral("0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a");

    /** @brief Eight codes in the shape the client makes: XXXX-XXXX-XXXX. */
    QStringList backupCodes() {
        return {
            QStringLiteral("ABCD-EFGH-JKMN"), QStringLiteral("PQRS-TVWX-YZ01"),
            QStringLiteral("2345-6789-ABCD"), QStringLiteral("EFGH-JKMN-PQRS"),
            QStringLiteral("TVWX-YZ01-2345"), QStringLiteral("6789-ABCD-EFGH"),
            QStringLiteral("JKMN-PQRS-TVWX"), QStringLiteral("YZ01-2345-6789"),
        };
    }

    /** @brief A real initiator state - what a stored DM session now holds. */
    synapsys::crypto::DmRatchet::State freshRatchetState() {
        QByteArray secret(32, 0);
        randombytes_buf(secret.data(), secret.size());

        QByteArray spkPriv(crypto_scalarmult_SCALARBYTES, 0), spkPub(crypto_scalarmult_BYTES, 0);
        crypto_box_keypair(reinterpret_cast<unsigned char*>(spkPub.data()),
                           reinterpret_cast<unsigned char*>(spkPriv.data()));

        return synapsys::crypto::DmRatchet::initiator(secret, spkPub);
    }

    QByteArray freshSessionKey() {
        QByteArray k(32, 0);
        randombytes_buf(k.data(), static_cast<size_t>(k.size()));
        return k;
    }

}

class TestLocalVault : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void init();          // runs before every test function

    void sealOpenRoundTrip();
    void openWithWrongKeyThrows();
    void openRejectsTruncatedCiphertext();

    void unlockCreatesVaultAndIsStable();
    void aRotationKeepsTheOldKeyUnderTheNewOne();
    void aRotationNeedsTheVaultsCurrentKey();
    void anEnvelopeNamesItsKeyAndOpensUnderIt();

    void passwordChangeKeepsStoresReadable();

    void backupCodeSecretIsNormalisedAndSeparated();
    void aCurrentBackupCodeOpensItsWrapHoweverItIsTyped();
    void aVaultRecordsTheServerItBelongsTo();
    void backupCodeRecoveryKeepsStoresReadable();
    void aPasswordChangeEndsTheBackupCodeWraps();
    void aRecoveryEndsEveryBackupCodeWrap();
    void wrongBackupCodeThrowsAndChangesNothing();
    void regeneratingCodesReplacesEveryWrap();
    void purgeRemovesTheVaultAndEveryStoreFile();

    void sessionsArePerDevice();
    void unopenableVaultResetsAndReportsIt();
    void theOtherSealedStoresAreSetAsideAndPurgedToo();
    void anAccountIdThatCouldBeAPathIsRefused();
    void purgeTouchesNothingOutsideTheDataDirectory();

    void aDeviceKeyOpensTheVaultThroughAPasswordChange();
    void aWrongDeviceKeyOpensNothingAndSetsNothingAside();
    void thePasswordWrapKeepsItsSettingAndAnOldOneIsMadeAgain();
    void aServerNamingAnotherAccountIsCaught();
    void aPasswordChangeKeepsBothWrapsUntilItIsSettled();
    void anOldPasswordDropsANeverAnsweredChange();
    void aChangeNeverAnsweredKeepsItsWrapThroughTheNext();
    void aChangeWithoutANewKeyStillWrapsTheNewPassword();
    void codesWrappedUnderAReplacedKeyGoToTheNewOne();
    void aLongRunOfRotationsStillRedirects();
    void aVaultFromBeforeKeyIdsKnowsItsCurrentKey();
    void purgeTakesWhatWasSetAsideToo();
    void anIdentityFileWithForeignPublicKeysIsRefused();

    void thePasswordCheckOpensAndChangesNothing();
    void appLockSettingsAreKeptPerAccount();
    void theAppLockWaitsLongerAfterEachWrongPassword();

private:
    static void wipeAccountFiles();
};

void TestLocalVault::initTestCase() {
    QCOMPARE(sodium_init() >= 0, true);

    // Keeps every write inside ~/.qttest rather than the real application data
    // directory - these tests delete files by pattern.
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_localvault"));

    QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
}

void TestLocalVault::init() {
    wipeAccountFiles();
}

void TestLocalVault::wipeAccountFiles() {
    QDir dir(LocalVault::dataDir());
    if (!dir.exists()) return;

    for (const QString& name : dir.entryList({QStringLiteral("dm_*"), QStringLiteral("saved_messages_*"),
                                              QStringLiteral("member_notes_*"), QStringLiteral("favourite_channels_*"),
                                              QStringLiteral("notify_settings_*")}, QDir::Files))
        QFile::remove(dir.absoluteFilePath(name));
}

void TestLocalVault::anAccountIdThatCouldBeAPathIsRefused() {
    // The id becomes part of file names; one with a separator in it would
    // name files somewhere else.
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, LocalVault::unlock(QStringLiteral("../etc"), kSecret, kServer));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, LocalVault::unlock(QStringLiteral("a/b"), kSecret, kServer));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, LocalVault::unlock(QString(), kSecret, kServer));

    QVERIFY(LocalVault::isAccountId(QStringLiteral("0123456789ABCDEF0123456789ABCDEF")));
    QVERIFY(!LocalVault::isAccountId(QStringLiteral("0123456789ABCDEF0123456789ABCDEF.json")));

    // One case only: another would name other files on a case-sensitive disk.
    QVERIFY(!LocalVault::isAccountId(QStringLiteral("0123456789abcdef0123456789abcdef")));

    // Nothing that a path, a name filter or a folder walk could take apart.
    QVERIFY(!LocalVault::isAccountId(QStringLiteral("*")));
    QVERIFY(!LocalVault::isAccountId(QStringLiteral("0123456789ABCDEF0123456789ABCDE?")));
    QVERIFY(!LocalVault::isAccountId(QStringLiteral("../../../../../../../../../../..")));
    QVERIFY(LocalVault::accountFile(QStringLiteral("dm_vault_"), QStringLiteral("..")).isEmpty());
    QVERIFY(LocalVault::accountFile(QStringLiteral("dm_session_"), kAccount, QStringLiteral("../x")).isEmpty());
    QVERIFY(LocalVault::accountFolder(QStringLiteral("gifs"), QStringLiteral("../..")).isEmpty());
}

void TestLocalVault::purgeTouchesNothingOutsideTheDataDirectory() {
    // A folder beside the data directory, and an account id that would climb
    // out to it: the purge removes nothing, wherever the id points.
    const QString data = LocalVault::dataDir();
    QDir().mkpath(data + QStringLiteral("/attachments/dm"));

    const QString outside = QFileInfo(data).absolutePath() + QStringLiteral("/purge-target");
    QDir().mkpath(outside);
    QFile marker(outside + QStringLiteral("/keep.txt"));
    QVERIFY(marker.open(QIODevice::WriteOnly));
    marker.write("still here");
    marker.close();

    const QString climbing = QStringLiteral("../../") + QFileInfo(outside).fileName();
    QCOMPARE(LocalVault::purge(climbing), 0);
    QCOMPARE(LocalVault::purge(QStringLiteral("*")), 0);
    QCOMPARE(LocalVault::setAside(climbing), 0);
    QVERIFY(QFile::exists(outside + QStringLiteral("/keep.txt")));
    QDir(outside).removeRecursively();
}

// --- The envelope ---

void TestLocalVault::sealOpenRoundTrip() {
    const QByteArray key = freshSessionKey();
    const QByteArray plain = QByteArrayLiteral("the quick brown fox \xF0\x9F\xA6\x8A");

    const QJsonObject envelope = LocalVault::seal(key, plain);
    QVERIFY(envelope.contains("nonce"));
    QVERIFY(envelope.contains("cipher"));
    QVERIFY(!envelope.contains("salt"));   // a key, not a password: nothing to stretch

    QCOMPARE(LocalVault::open(key, envelope), plain);
}

void TestLocalVault::openWithWrongKeyThrows() {
    const QJsonObject envelope = LocalVault::seal(freshSessionKey(), QByteArrayLiteral("payload"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::open(freshSessionKey(), envelope));
}

void TestLocalVault::openRejectsTruncatedCiphertext() {
    const QByteArray key = freshSessionKey();
    QJsonObject envelope = LocalVault::seal(key, QByteArrayLiteral("payload"));
    envelope["cipher"] = QString::fromLatin1(QByteArray(4, 'x').toBase64());
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::open(key, envelope));
}

// --- Unlocking and re-keying ---

void TestLocalVault::unlockCreatesVaultAndIsStable() {
    QVERIFY(!LocalVault::exists(kAccount));

    const auto first = LocalVault::unlock(kAccount, kSecret, kServer);
    QCOMPARE(first.masterKey.size(), int(crypto_secretbox_KEYBYTES));
    QCOMPARE(first.reset, false);
    QVERIFY(LocalVault::exists(kAccount));

    const auto second = LocalVault::unlock(kAccount, kSecret, kServer);
    QCOMPARE(second.masterKey, first.masterKey);
    QCOMPARE(second.reset, false);
}

void TestLocalVault::aRotationKeepsTheOldKeyUnderTheNewOne() {
    const QByteArray before = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    // Settled at once: the new password opens a new key, and the old one
    // comes with it until every file is sealed again.
    const auto made = LocalVault::beginRotation(kAccount, before, kSecret2, true);
    QCOMPARE(made.newKey.size(), int(crypto_secretbox_KEYBYTES));
    QVERIFY(made.newKey != before);
    QVERIFY(LocalVault::rotationInProgress(kAccount));

    const auto after = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(after.reset, false);
    QCOMPARE(after.masterKey, made.newKey);
    QCOMPARE(after.oldKeys, QList<QByteArray>{ before });
    QCOMPARE(LocalVault::oldKeysFor(kAccount, made.newKey), QList<QByteArray>{ before });

    // A second one before the first is done keeps both, newest first.
    const auto again = LocalVault::beginRotation(kAccount, made.newKey, kSecret3, true);
    QCOMPARE(LocalVault::oldKeysFor(kAccount, again.newKey), (QList<QByteArray>{ made.newKey, before }));

    // Done: the old keys leave the vault, and nothing is held for an old key.
    QVERIFY(!LocalVault::finishRotation(kAccount, made.newKey));
    QVERIFY(LocalVault::finishRotation(kAccount, again.newKey));
    QVERIFY(!LocalVault::rotationInProgress(kAccount));
    const auto last = LocalVault::unlock(kAccount, kSecret3, kServer);
    QCOMPARE(last.masterKey, again.newKey);
    QVERIFY(last.oldKeys.isEmpty());
    QVERIFY(!LocalVault::readJson(LocalVault::dataDir() + "/dm_vault_" + kAccount + ".json").contains("rotation"));
}

void TestLocalVault::aRotationNeedsTheVaultsCurrentKey() {
    const QByteArray before = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    const auto made = LocalVault::beginRotation(kAccount, before, kSecret2, true);

    // A copy of the replaced key, held somewhere too long, makes nothing:
    // what was written since would be under a key nothing keeps.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::beginRotation(kAccount, before, kSecret3, true));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::setDeviceWrap(kAccount, before, LocalVault::newDeviceKey()));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::setBackupCodeWraps(kAccount, before, backupCodes()));
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2, kServer).masterKey, made.newKey);

    // Held for the session, the old key wraps as the new one.
    LocalVault::holdKeys(made.newKey, { before });
    const QByteArray deviceKey = LocalVault::newDeviceKey();
    LocalVault::setDeviceWrap(kAccount, before, deviceKey);
    QCOMPARE(LocalVault::unlockWithDeviceKey(kAccount, deviceKey), made.newKey);
    LocalVault::forgetKeys();
}

void TestLocalVault::anEnvelopeNamesItsKeyAndOpensUnderIt() {
    const QByteArray oldKey = freshSessionKey();
    const QByteArray newKey = freshSessionKey();
    const QByteArray plain = QByteArrayLiteral("payload");

    const QJsonObject underOld = LocalVault::seal(oldKey, plain);
    QCOMPARE(underOld["kid"].toString(), LocalVault::keyId(oldKey));
    QCOMPARE(LocalVault::keyId(oldKey).size(), 16);
    QVERIFY(LocalVault::keyId(oldKey) != LocalVault::keyId(newKey));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::open(newKey, underOld));

    // Held: what names the old key opens under it, whichever key is given;
    // and sealing under the old key seals under the new.
    LocalVault::holdKeys(newKey, { oldKey });
    QCOMPARE(LocalVault::open(newKey, underOld), plain);
    const QJsonObject redirected = LocalVault::seal(oldKey, plain);
    QCOMPARE(redirected["kid"].toString(), LocalVault::keyId(newKey));
    QCOMPARE(LocalVault::open(oldKey, redirected), plain);

    // From before key ids: opens under an old key held.
    QJsonObject legacy = underOld;
    legacy.remove("kid");
    QCOMPARE(LocalVault::open(newKey, legacy), plain);

    // Released: the old key is gone, and still nothing is sealed under it.
    LocalVault::releaseOldKeys(newKey);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::open(newKey, underOld));
    QCOMPARE(LocalVault::seal(oldKey, plain)["kid"].toString(), LocalVault::keyId(newKey));

    LocalVault::forgetKeys();
    QCOMPARE(LocalVault::seal(oldKey, plain)["kid"].toString(), LocalVault::keyId(oldKey));
}

// --- The regression test ---

void TestLocalVault::passwordChangeKeepsStoresReadable() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    const auto ratchet = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, kDevice, masterKey, ratchet);

    // The user changes their password: a new key, and the file not sealed again yet.
    DmSessionStore::closeAll();
    LocalVault::beginRotation(kAccount, masterKey, kSecret2, true);

    // Next login, new password: the old key comes with the new one.
    const auto reopened = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(reopened.reset, false);
    QCOMPARE(reopened.discarded, 0);
    QVERIFY(reopened.masterKey != masterKey);
    LocalVault::holdKeys(reopened.masterKey, reopened.oldKeys);

    const DmSessionStore::Session loaded =
        DmSessionStore::load(kAccount, kPeer, kDevice, reopened.masterKey);
    QCOMPARE(loaded.ratchet.rootKey,      ratchet.rootKey);
    QCOMPARE(loaded.ratchet.sendChainKey,  ratchet.sendChainKey);
    DmSessionStore::closeAll();
    LocalVault::forgetKeys();
}

// --- Backup-code wraps - the path that preserves data ---

void TestLocalVault::backupCodeSecretIsNormalisedAndSeparated() {
    const QString canonical = LocalVault::backupCodeSecret(QStringLiteral("ABCD-EFGH-JKMN"));

    // RecoveryForm sends trimmed().toUpper(); typing it any other way must
    // still open the wrap, or the everyday recovery path breaks on a stray
    // space.
    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("  abcd-efgh-jkmn  ")), canonical);
    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("AbCd-eFgH-jKmN")), canonical);

    QVERIFY(LocalVault::backupCodeSecret(QStringLiteral("PQRS-TVWX-YZ01")) != canonical);
    // Anything that is not a code has no secret, so it opens no wrap.
    QVERIFY(LocalVault::backupCodeSecret(QStringLiteral("ABCDE-FGHIJ")).isEmpty());
    QVERIFY(LocalVault::backupCodeSecret(QString()).isEmpty());

    // Domain-separated: not a bare hash of the code.
    QCOMPARE(canonical.size(), 64);
    QVERIFY(canonical != QString::fromLatin1(
        QCryptographicHash::hash(QByteArrayLiteral("ABCDEFGHJKMN"),
                                 QCryptographicHash::Sha256).toHex()));
}

void TestLocalVault::aVaultRecordsTheServerItBelongsTo() {
    const QByteArray serverA(crypto_sign_PUBLICKEYBYTES, '\x0a'), serverB(crypto_sign_PUBLICKEYBYTES, '\x0b');
    const QString tagA = LocalVault::serverTag(serverA);
    QCOMPARE(tagA.size(), 32);
    QVERIFY(tagA != LocalVault::serverTag(serverB));
    QVERIFY(LocalVault::serverTag(QByteArray(31, '\x0a')).isEmpty());

    // Recorded when the vault is made, and not moved by a later unlock.
    LocalVault::unlock(kAccount, kSecret, tagA);
    QCOMPARE(LocalVault::boundServer(kAccount), tagA);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, LocalVault::serverTag(serverB)).reset, false);
    QCOMPARE(LocalVault::boundServer(kAccount), tagA);

    // No vault, no server.
    QVERIFY(LocalVault::boundServer(QStringLiteral("00000000000000000000000000000000")).isEmpty());
}

void TestLocalVault::aCurrentBackupCodeOpensItsWrapHoweverItIsTyped() {
    // Codes made on this device are read the way the server reads their
    // verifiers: case, spaces and dashes aside, O as 0, I and L as 1.
    const QString shown = QStringLiteral("7K2M-Q9XB-41TZ");
    const QString canonical = LocalVault::backupCodeSecret(shown);

    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("7k2m q9xb 41tz")), canonical);
    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("7K2MQ9XB4ITZ")), canonical);
    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("7K2M-Q9XB-4LTZ")), canonical);

    // Not the verifier the server holds: what the server is sent never opens the vault.
    QVERIFY(canonical != synapsys::auth::backupCodeVerifier(shown));

    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    QStringList codes = synapsys::auth::newBackupCodes();
    LocalVault::setBackupCodeWraps(kAccount, masterKey, codes);

    LocalVault::recoverWithBackupCode(kAccount, codes.at(5).toLower().remove(u'-'), kSecret2);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2, kServer).oldKeys, QList<QByteArray>{ masterKey });
}

void TestLocalVault::backupCodeRecoveryKeepsStoresReadable() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    const auto ratchet = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, kDevice, masterKey, ratchet);
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 8);

    // The user is locked out and recovers with one code. The old password is
    // gone and never presented again.
    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("tvwx-yz01-2345"), kSecret2);

    // A new key, as at a password change; the old one comes with it.
    const auto reopened = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(reopened.reset, false);
    QCOMPARE(reopened.discarded, 0);
    QVERIFY(reopened.masterKey != masterKey);
    QCOMPARE(reopened.oldKeys, QList<QByteArray>{ masterKey });

    // The conversation survived. This is the whole feature.
    DmSessionStore::closeAll();
    LocalVault::holdKeys(reopened.masterKey, reopened.oldKeys);
    QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDevice, reopened.masterKey).ratchet.rootKey, ratchet.rootKey);
    DmSessionStore::closeAll();
    LocalVault::forgetKeys();
}

void TestLocalVault::aPasswordChangeEndsTheBackupCodeWraps() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    // Pending, the codes still open the old key; settled, they held the key
    // that went, and go with it. New codes are wrapped under the new one.
    const auto made = LocalVault::beginRotation(kAccount, masterKey, kSecret2, false);
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 8);
    QVERIFY(LocalVault::settleRotation(kAccount, made.wrapId, true));
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 0);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCD-EFGH-JKMN"), kSecret3));

    LocalVault::setBackupCodeWraps(kAccount, made.newKey, backupCodes());
    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCD-EFGH-JKMN"), kSecret3);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret3, kServer).oldKeys, (QList<QByteArray>{ made.newKey, masterKey }));
}

void TestLocalVault::aRecoveryEndsEveryBackupCodeWrap() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCD-EFGH-JKMN"), kSecret2);
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 0);

    // The server consumed that code, so its wrap must be gone too - otherwise a
    // spent code written on a discarded piece of paper still opens the vault.
    // The unused ones held the key that was replaced, and went with it.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCD-EFGH-JKMN"), kSecret3));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("PQRS-TVWX-YZ01"), kSecret3));
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2, kServer).oldKeys, QList<QByteArray>{ masterKey });
}

void TestLocalVault::wrongBackupCodeThrowsAndChangesNothing() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ZZZZ-ZZZZ-ZZZZ"), kSecret2));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCDE-FGHIJ"), kSecret2));

    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 8);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, kServer).masterKey, masterKey);
}

void TestLocalVault::regeneratingCodesReplacesEveryWrap() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    const QStringList fresh = {QStringLiteral("NEWA-BBBC-CCCC"), QStringLiteral("NEWD-DEEE-FFFF")};
    LocalVault::setBackupCodeWraps(kAccount, masterKey, fresh);

    // Regenerating invalidates the old codes server-side, so their wraps must
    // go with them rather than accumulating.
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 2);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCD-EFGH-JKMN"), kSecret2));

    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("NEWA-BBBC-CCCC"), kSecret2);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2, kServer).oldKeys, QList<QByteArray>{ masterKey });
}

// --- purge - the path that destroys data, on purpose ---

void TestLocalVault::sessionsArePerDevice() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    // One ratchet per device of the peer, each in a file of its own.
    const QString otherDevice(32, QLatin1Char('e'));
    const auto first = freshRatchetState(), second = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, kDevice, masterKey, first);
    DmSessionStore::store(kAccount, kPeer, otherDevice, masterKey, second);
    DmSessionStore::closeAll();

    QCOMPARE(DmSessionStore::load(kAccount, kPeer, kDevice, masterKey).ratchet.rootKey, first.rootKey);
    QCOMPARE(DmSessionStore::load(kAccount, kPeer, otherDevice, masterKey).ratchet.rootKey, second.rootKey);
    QCOMPARE(DmSessionStore::devices(kAccount, kPeer), (QStringList{ kDevice, otherDevice }));
    DmSessionStore::closeAll();

    // Both are the account's store files: they go aside, and with a purge.
    QCOMPARE(LocalVault::setAside(kAccount), 3);   // two sessions and the vault
    QVERIFY(!DmSessionStore::existsAny(kAccount, kPeer));
}

void TestLocalVault::purgeRemovesTheVaultAndEveryStoreFile() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    DmSessionStore::store(kAccount, kPeer, kDevice, masterKey, freshRatchetState());
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    const QString sessionPath = LocalVault::dataDir() + "/dm_session_" + kAccount + "_" + kPeer + "_" + kDevice + ".json";
    QVERIFY(QFile::exists(sessionPath));
    QVERIFY(LocalVault::exists(kAccount));

    // Seed-phrase recovery. The account comes back, the DM material does not.
    const int removed = LocalVault::purge(kAccount);
    QCOMPARE(removed, 2);                       // the session file and the vault
    QVERIFY(!QFile::exists(sessionPath));
    QVERIFY(!LocalVault::exists(kAccount));
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 0);

    // And the next login starts cleanly rather than reporting a reset.
    const auto fresh = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(fresh.reset, false);
    QCOMPARE(fresh.discarded, 0);
    QVERIFY(fresh.masterKey != masterKey);
}

void TestLocalVault::theOtherSealedStoresAreSetAsideAndPurgedToo() {
    const QStringList prefixes = { QStringLiteral("saved_messages_"), QStringLiteral("member_notes_"),
                                   QStringLiteral("favourite_channels_"), QStringLiteral("notify_settings_") };
    const auto writeStores = [&prefixes] {
        for (const QString& prefix : prefixes) {
            QFile f(LocalVault::dataDir() + "/" + prefix + kAccount + ".json");
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("{}");
        }
    };

    LocalVault::unlock(kAccount, kSecret, kServer);
    writeStores();

    // A secret that opens nothing: the stores go aside with the rest, so an
    // empty one made under the new key cannot overwrite them.
    const auto unlocked = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(unlocked.reset, true);
    for (const QString& prefix : prefixes) {
        QVERIFY(!QFile::exists(LocalVault::dataDir() + "/" + prefix + kAccount + ".json"));
        QCOMPARE(QDir(LocalVault::dataDir()).entryList({ prefix + kAccount + ".json.unreadable-*" }, QDir::Files).size(), 1);
    }

    // Purged, the set-aside copies go as well.
    writeStores();
    LocalVault::purge(kAccount);
    for (const QString& prefix : prefixes) {
        QVERIFY(!QFile::exists(LocalVault::dataDir() + "/" + prefix + kAccount + ".json"));
        QCOMPARE(QDir(LocalVault::dataDir()).entryList({ prefix + kAccount + ".json*" }, QDir::Files).size(), 0);
    }
}

void TestLocalVault::unopenableVaultResetsAndReportsIt() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    DmSessionStore::store(kAccount, kPeer, kDevice, masterKey, freshRatchetState());

    const QString sessionPath = LocalVault::dataDir() + "/dm_session_" + kAccount + "_" + kPeer + "_" + kDevice + ".json";
    QVERIFY(QFile::exists(sessionPath));

    // The password was changed on another device: this one now logs in with a
    // secret that opens nothing here.
    const auto unlocked = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(unlocked.reset, true);
    QCOMPARE(unlocked.discarded, 1);
    QVERIFY(!QFile::exists(sessionPath));
    QCOMPARE(unlocked.masterKey.size(), int(crypto_secretbox_KEYBYTES));
    QVERIFY(unlocked.masterKey != masterKey);

    // Set aside, not deleted: the old material is still there under a dated
    // suffix, still sealed, for whoever has the password that opens it.
    const QStringList aside = QDir(LocalVault::dataDir()).entryList(
        { QStringLiteral("dm_session_%1_%2_%3.json.unreadable-*").arg(kAccount, kPeer, kDevice) }, QDir::Files);
    QCOMPARE(aside.size(), 1);
    QVERIFY(QFile::exists(LocalVault::dataDir() + "/" + aside.first()));

    // And the fresh vault is usable from here on.
    const auto again = LocalVault::unlock(kAccount, kSecret2, kServer);
    QCOMPARE(again.reset, false);
    QCOMPARE(again.masterKey, unlocked.masterKey);
}

void TestLocalVault::aDeviceKeyOpensTheVaultThroughAPasswordChange() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    const QByteArray deviceKey = LocalVault::newDeviceKey();
    QCOMPARE(deviceKey.size(), LocalVault::kDeviceKeyBytes);

    QVERIFY(!LocalVault::hasDeviceWrap(kAccount));
    LocalVault::setDeviceWrap(kAccount, masterKey, deviceKey);
    QVERIFY(LocalVault::hasDeviceWrap(kAccount));
    QCOMPARE(LocalVault::unlockWithDeviceKey(kAccount, deviceKey), masterKey);

    // A password change makes a new key: the device wrap held the old one
    // and goes; wrapped again under the same device key, it opens the new
    // one, and the old keys come with it until the files are sealed again.
    const auto made = LocalVault::beginRotation(kAccount, masterKey, kSecret2, true);
    QVERIFY(!LocalVault::hasDeviceWrap(kAccount));
    QVERIFY(LocalVault::unlockWithDeviceKey(kAccount, deviceKey).isEmpty());
    LocalVault::setDeviceWrap(kAccount, made.newKey, deviceKey);
    QCOMPARE(LocalVault::unlockWithDeviceKey(kAccount, deviceKey), made.newKey);
    QCOMPARE(LocalVault::oldKeysFor(kAccount, made.newKey), QList<QByteArray>{ masterKey });

    // One device wrap at a time: a new key replaces the old.
    const QByteArray next = LocalVault::newDeviceKey();
    LocalVault::setDeviceWrap(kAccount, made.newKey, next);
    QVERIFY(LocalVault::unlockWithDeviceKey(kAccount, deviceKey).isEmpty());
    QCOMPARE(LocalVault::unlockWithDeviceKey(kAccount, next), made.newKey);

    // Forgetting the login takes the wrap with it.
    LocalVault::removeDeviceWrap(kAccount);
    QVERIFY(!LocalVault::hasDeviceWrap(kAccount));
    QVERIFY(LocalVault::unlockWithDeviceKey(kAccount, next).isEmpty());
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2, kServer).masterKey, made.newKey);
}

void TestLocalVault::aWrongDeviceKeyOpensNothingAndSetsNothingAside() {
    // No vault: nothing opens, and none is made.
    QVERIFY(LocalVault::unlockWithDeviceKey(kAccount, LocalVault::newDeviceKey()).isEmpty());
    QVERIFY(!LocalVault::exists(kAccount));

    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::setDeviceWrap(kAccount, masterKey, LocalVault::newDeviceKey());

    // Another key, or one of the wrong size, opens nothing and leaves the vault be.
    QVERIFY(LocalVault::unlockWithDeviceKey(kAccount, LocalVault::newDeviceKey()).isEmpty());
    QVERIFY(LocalVault::unlockWithDeviceKey(kAccount, QByteArray(16, 'x')).isEmpty());
    QVERIFY(LocalVault::exists(kAccount));
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, kServer).masterKey, masterKey);
}

void TestLocalVault::thePasswordWrapKeepsItsSettingAndAnOldOneIsMadeAgain() {
    const QString path = LocalVault::dataDir() + "/dm_vault_" + kAccount + ".json";

    // A new wrap says what it was made under.
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    QJsonObject wrap = LocalVault::readJson(path)["wraps"].toArray().first().toObject();
    QCOMPARE(wrap["type"].toString(), QStringLiteral("password"));
    QCOMPARE(static_cast<unsigned long long>(wrap["ops"].toDouble()), static_cast<unsigned long long>(crypto_pwhash_OPSLIMIT_MODERATE));
    QCOMPARE(static_cast<size_t>(wrap["mem"].toDouble()), static_cast<size_t>(crypto_pwhash_MEMLIMIT_MODERATE));

    // As an older version wrote it: the interactive setting, and none stored.
    QByteArray salt(crypto_pwhash_SALTBYTES, 0);
    randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));
    QByteArray wrappingKey(crypto_secretbox_KEYBYTES, 0);
    const QByteArray secret = kSecret.toUtf8();
    QCOMPARE(crypto_pwhash(reinterpret_cast<unsigned char*>(wrappingKey.data()), static_cast<unsigned long long>(wrappingKey.size()),
                           secret.constData(), static_cast<unsigned long long>(secret.size()),
                           reinterpret_cast<const unsigned char*>(salt.constData()),
                           crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE,
                           crypto_pwhash_ALG_DEFAULT), 0);
    QJsonObject legacy = LocalVault::seal(wrappingKey, masterKey);
    legacy["type"] = QStringLiteral("password");
    legacy["salt"] = QString::fromLatin1(salt.toBase64());

    QJsonObject vault = LocalVault::readJson(path);
    vault["version"] = 1;
    vault["wraps"] = QJsonArray{ legacy };
    LocalVault::writeJsonAtomically(path, vault);

    // Still opens, and is made again under today's setting.
    const auto unlocked = LocalVault::unlock(kAccount, kSecret, kServer);
    QCOMPARE(unlocked.reset, false);
    QCOMPARE(unlocked.masterKey, masterKey);

    wrap = LocalVault::readJson(path)["wraps"].toArray().first().toObject();
    QCOMPARE(static_cast<unsigned long long>(wrap["ops"].toDouble()), static_cast<unsigned long long>(crypto_pwhash_OPSLIMIT_MODERATE));
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, kServer).masterKey, masterKey);

    // A setting far past any this version makes is not run at all.
    vault = LocalVault::readJson(path);
    QJsonArray wraps = vault["wraps"].toArray();
    wrap = wraps.first().toObject();
    wrap["mem"] = 64.0 * 1024 * 1024 * 1024;
    wraps[0] = wrap;
    vault["wraps"] = wraps;
    LocalVault::writeJsonAtomically(path, vault);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, kServer).reset, true);
}

void TestLocalVault::aServerNamingAnotherAccountIsCaught() {
    QFile::remove(KnownAccounts::path());
    const QString other = QStringLiteral("0123456789abcdef0123456789abcdef");
    const QString elsewhere = QStringLiteral("1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b1b");

    QCOMPARE(KnownAccounts::check(kServer, "7", "Alice", kAccount), KnownAccounts::Verdict::New);
    KnownAccounts::remember(kServer, "7", "Alice", kAccount);
    QCOMPARE(KnownAccounts::check(kServer, "7", "alice", kAccount.toLower()), KnownAccounts::Verdict::Same);

    // The same user, or the same name, as another account.
    QCOMPARE(KnownAccounts::check(kServer, "7", "Alice", other), KnownAccounts::Verdict::Changed);
    QCOMPARE(KnownAccounts::check(kServer, "8", "ALICE", other), KnownAccounts::Verdict::Changed);

    // Somebody else entirely, and the same names on another server, are new.
    QCOMPARE(KnownAccounts::check(kServer, "8", "Bob", other), KnownAccounts::Verdict::New);
    QCOMPARE(KnownAccounts::check(elsewhere, "7", "Alice", other), KnownAccounts::Verdict::New);

    // Nor may a new user come as this device's account: its vault would be set aside.
    QCOMPARE(KnownAccounts::check(kServer, "8", "Bob", kAccount), KnownAccounts::Verdict::Changed);
    QVERIFY(KnownAccounts::heldByAnother(kServer, "8", "Bob", kAccount));
    QVERIFY(!KnownAccounts::heldByAnother(kServer, "7", "Alice", kAccount));
    QVERIFY(KnownAccounts::sameName(QStringLiteral(" Alice"), QStringLiteral("aLICE")));
    QVERIFY(!KnownAccounts::sameName(QStringLiteral("Alice"), QStringLiteral("AIice")));

    // A rename takes the name along: the old one is free for whoever has it now.
    KnownAccounts::remember(kServer, "7", "Alicia", kAccount);
    QCOMPARE(KnownAccounts::check(kServer, "9", "Alice", other), KnownAccounts::Verdict::New);
    QCOMPARE(KnownAccounts::check(kServer, "7", "Alicia", kAccount), KnownAccounts::Verdict::Same);

    // Forgotten only when the user starts over with the server, or deletes the account.
    KnownAccounts::forgetAccount(kServer, kAccount);
    QCOMPARE(KnownAccounts::check(kServer, "7", "Alicia", other), KnownAccounts::Verdict::New);
    KnownAccounts::remember(kServer, "7", "Alicia", kAccount);
    KnownAccounts::forgetServer(kServer);
    QCOMPARE(KnownAccounts::check(kServer, "7", "Alicia", other), KnownAccounts::Verdict::New);

    QFile::remove(KnownAccounts::path());
}

void TestLocalVault::aPasswordChangeKeepsBothWrapsUntilItIsSettled() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    // Sent, not yet answered: either password opens the vault, each to its key.
    const auto refused = LocalVault::beginRotation(kAccount, masterKey, kSecret2, false);
    QVERIFY(!refused.wrapId.isEmpty());
    QVERIFY(LocalVault::rotationInProgress(kAccount));

    // Refused: the new key goes with its wrap, the old password still opens the old key.
    QVERIFY(LocalVault::settleRotation(kAccount, refused.wrapId, false));
    QVERIFY(!LocalVault::settleRotation(kAccount, refused.wrapId, true));
    auto opened = LocalVault::unlock(kAccount, kSecret, kServer);
    QVERIFY(!opened.reset);
    QCOMPARE(opened.masterKey, masterKey);
    QVERIFY(opened.oldKeys.isEmpty());
    QVERIFY(!LocalVault::rotationInProgress(kAccount));

    // Taken: the new key stays, the old wrap goes, the old key waits under the new.
    const auto taken = LocalVault::beginRotation(kAccount, masterKey, kSecret2, false);
    QVERIFY(LocalVault::settleRotation(kAccount, taken.wrapId, true));
    opened = LocalVault::unlock(kAccount, kSecret2, kServer);
    QVERIFY(!opened.reset);
    QCOMPARE(opened.masterKey, taken.newKey);
    QCOMPARE(opened.oldKeys, QList<QByteArray>{ masterKey });

    // Never answered: the next login with the new password takes the new key,
    // keeps both old ones, and only its own wrap.
    const auto lost = LocalVault::beginRotation(kAccount, taken.newKey, kSecret3, false);
    opened = LocalVault::unlock(kAccount, kSecret3, kServer);
    QVERIFY(!opened.reset);
    QCOMPARE(opened.masterKey, lost.newKey);
    QCOMPARE(opened.oldKeys, (QList<QByteArray>{ taken.newKey, masterKey }));
    QVERIFY(!LocalVault::readJson(LocalVault::dataDir() + "/dm_vault_" + kAccount + ".json").contains("pending"));
    opened = LocalVault::unlock(kAccount, kSecret2, kServer);
    QVERIFY(opened.reset);
}

void TestLocalVault::anOldPasswordDropsANeverAnsweredChange() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::beginRotation(kAccount, masterKey, kSecret2, false);

    // The change never reached the server: the old password signs in, and
    // the new key goes with the wrap that opened it.
    const auto opened = LocalVault::unlock(kAccount, kSecret, kServer);
    QVERIFY(!opened.reset);
    QCOMPARE(opened.masterKey, masterKey);
    QVERIFY(opened.oldKeys.isEmpty());
    QVERIFY(!LocalVault::rotationInProgress(kAccount));
    QVERIFY(LocalVault::unlock(kAccount, kSecret2, kServer).reset);
}

void TestLocalVault::aChangeNeverAnsweredKeepsItsWrapThroughTheNext() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    // Sent, applied by the server, never answered; then another, refused.
    const auto lost = LocalVault::beginRotation(kAccount, masterKey, kSecret2, false);
    const auto refused = LocalVault::beginRotation(kAccount, masterKey, kSecret3, false);
    QVERIFY(LocalVault::hasPendingChange(kAccount));
    QVERIFY(LocalVault::settleRotation(kAccount, refused.wrapId, false));
    QVERIFY(LocalVault::hasPendingChange(kAccount));

    // Nothing settled while one waits: it would drop the wrap the server's password opens.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::beginRotation(kAccount, masterKey, kSecret3, true));

    // The server holds the first: its password opens its key, with the old one,
    // and the codes, which held the old key, are said to be stale.
    QVERIFY(!LocalVault::backupCodesStale(kAccount));
    const auto opened = LocalVault::unlock(kAccount, kSecret2, kServer);
    QVERIFY(!opened.reset);
    QCOMPARE(opened.masterKey, lost.newKey);
    QCOMPARE(opened.oldKeys, QList<QByteArray>{ masterKey });
    QVERIFY(!LocalVault::hasPendingChange(kAccount));
    QVERIFY(LocalVault::backupCodesStale(kAccount));

    // New codes, under the new key: no longer stale.
    LocalVault::setBackupCodeWraps(kAccount, lost.newKey, backupCodes());
    QVERIFY(!LocalVault::backupCodesStale(kAccount));
}

void TestLocalVault::aChangeWithoutANewKeyStillWrapsTheNewPassword() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    // The fallback when no rotation can be made: the same key, under both passwords until settled.
    const QString wrap = LocalVault::addPasswordWrap(kAccount, masterKey, kSecret2);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, kServer).masterKey, masterKey);
    const QString again = LocalVault::addPasswordWrap(kAccount, masterKey, kSecret2);
    LocalVault::settlePasswordWrap(kAccount, again, true);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2, kServer).masterKey, masterKey);
    QVERIFY(LocalVault::unlock(kAccount, kSecret, kServer).reset);
    Q_UNUSED(wrap)

    // Never for a key a rotation replaced.
    LocalVault::forgetKeys();
    const QByteArray current = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    const auto made = LocalVault::beginRotation(kAccount, current, kSecret2, true);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::addPasswordWrap(kAccount, current, kSecret3));
    QVERIFY(!LocalVault::addPasswordWrap(kAccount, made.newKey, kSecret3).isEmpty());
}

void TestLocalVault::codesWrappedUnderAReplacedKeyGoToTheNewOne() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    const auto made = LocalVault::beginRotation(kAccount, masterKey, kSecret2, true);
    QVERIFY(LocalVault::finishRotation(kAccount, made.newKey));

    // The rotation is over, so no entry names the key: the password wrap does.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes()));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::setDeviceWrap(kAccount, masterKey, LocalVault::newDeviceKey()));

    // A worker that still held the old key, while the session holds both: wrapped under the new one.
    LocalVault::holdKeys(made.newKey, { masterKey });
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());
    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCD-EFGH-JKMN"), kSecret3);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret3, kServer).oldKeys, QList<QByteArray>{ made.newKey });
    LocalVault::forgetKeys();
}

void TestLocalVault::aLongRunOfRotationsStillRedirects() {
    // More rotations in one session than any chain limit: the first key still seals under the last.
    const QByteArray first = freshSessionKey();
    QByteArray previous = first;
    QByteArray last;
    for (int i = 0; i < 40; ++i) {
        last = freshSessionKey();
        LocalVault::holdKeys(last, { previous });
        LocalVault::releaseOldKeys(last);
        previous = last;
    }
    QCOMPARE(LocalVault::seal(first, QByteArrayLiteral("x"))["kid"].toString(), LocalVault::keyId(last));
    QVERIFY(LocalVault::isSucceededBy(first, last));
    QVERIFY(!LocalVault::isSucceededBy(last, first));
    LocalVault::dropKeys({ last });
    QCOMPARE(LocalVault::seal(first, QByteArrayLiteral("x"))["kid"].toString(), LocalVault::keyId(first));
    LocalVault::forgetKeys();
}

void TestLocalVault::aVaultFromBeforeKeyIdsKnowsItsCurrentKey() {
    const QString path = LocalVault::dataDir() + "/dm_vault_" + kAccount + ".json";
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;

    // As an older version wrote it: the password wrap says nothing of the key it holds.
    QJsonObject vault = LocalVault::readJson(path);
    QJsonArray wraps = vault["wraps"].toArray();
    QJsonObject wrap = wraps.at(0).toObject();
    wrap.remove("holds");
    wraps.replace(0, wrap);
    vault["wraps"] = wraps;
    LocalVault::writeJsonAtomically(path, vault);

    // A change waiting for its answer: its key is not the vault's yet, the old one still is.
    const auto pending = LocalVault::beginRotation(kAccount, masterKey, kSecret2, false);
    const QByteArray deviceKey = LocalVault::newDeviceKey();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::setDeviceWrap(kAccount, pending.newKey, deviceKey));
    LocalVault::setDeviceWrap(kAccount, masterKey, deviceKey);
    QCOMPARE(LocalVault::unlockWithDeviceKey(kAccount, deviceKey), masterKey);
    QVERIFY(!LocalVault::addPasswordWrap(kAccount, masterKey, kSecret3).isEmpty());
}

void TestLocalVault::purgeTakesWhatWasSetAsideToo() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    DmSessionStore::store(kAccount, kPeer, kDevice, masterKey, freshRatchetState());

    // Another password: the old material is set aside, readable with the old one.
    QVERIFY(LocalVault::unlock(kAccount, kSecret2, kServer).reset);
    QDir dir(LocalVault::dataDir());
    QVERIFY(!dir.entryList({ QStringLiteral("dm_vault_%1.json.unreadable-*").arg(kAccount) }, QDir::Files).isEmpty());

    // Deleting the account's DM material deletes that too.
    LocalVault::purge(kAccount);
    QVERIFY(dir.entryList({ QStringLiteral("dm_*%1*").arg(kAccount) }, QDir::Files).isEmpty());
}

void TestLocalVault::anIdentityFileWithForeignPublicKeysIsRefused() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    const auto made = DmIdentityService::generateAndStore(kAccount, masterKey);

    // Read back, the public keys are the ones the private keys make.
    const auto loaded = DmIdentityService::load(kAccount, masterKey);
    QCOMPARE(loaded.dhPublicKey, made.dhPublicKey);
    QCOMPARE(loaded.signPublicKey, made.signPublicKey);

    // Somebody else's public key in the clear part of the file is not taken.
    const QString path = LocalVault::dataDir() + "/dm_identity_" + kAccount + ".json";
    QVERIFY(QFile::exists(path));
    QJsonObject obj = LocalVault::readJson(path);
    QByteArray foreign(crypto_box_PUBLICKEYBYTES, 0);
    randombytes_buf(foreign.data(), static_cast<size_t>(foreign.size()));
    obj["dhPublicKey"] = QString::fromLatin1(foreign.toBase64());
    LocalVault::writeJsonAtomically(path, obj);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmIdentityService::load(kAccount, masterKey));
}

void TestLocalVault::thePasswordCheckOpensAndChangesNothing() {
    // No vault: nothing opens, and none is made.
    QVERIFY(LocalVault::openWithPassword(kAccount, kSecret).isEmpty());
    QVERIFY(!LocalVault::exists(kAccount));

    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret, kServer).masterKey;
    const QString path = LocalVault::dataDir() + "/dm_vault_" + kAccount + ".json";
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray before = file.readAll();
    file.close();

    // The password opens it, another opens nothing, and neither touches the file.
    QCOMPARE(LocalVault::openWithPassword(kAccount, kSecret), masterKey);
    QVERIFY(LocalVault::openWithPassword(kAccount, kSecret2).isEmpty());
    QVERIFY(LocalVault::openWithPassword(kAccount, QString()).isEmpty());
    QVERIFY(LocalVault::openWithPassword(QStringLiteral("../x"), kSecret).isEmpty());
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), before);
    file.close();

    // Nothing was set aside for the wrong one.
    const QStringList aside = QDir(LocalVault::dataDir()).entryList({QStringLiteral("*unreadable*")});
    QVERIFY2(aside.isEmpty(), qPrintable(aside.join(", ")));
    QCOMPARE(LocalVault::unlock(kAccount, kSecret, kServer).masterKey, masterKey);
}

void TestLocalVault::appLockSettingsAreKeptPerAccount() {
    namespace appLock = synapsys::utils::appLock;
    const QString other = QStringLiteral("0F1E2D3C4B5A69788796A5B4C3D2E1F0");
    appLock::forget(kAccount);
    appLock::forget(other);

    // Off until turned on, with the default idle time.
    QVERIFY(!appLock::enabled(kAccount));
    QCOMPARE(appLock::idleMinutes(kAccount), appLock::kDefaultIdleMinutes);

    appLock::store(kAccount, true, 15);
    QVERIFY(appLock::enabled(kAccount));
    QCOMPARE(appLock::idleMinutes(kAccount), 15);
    QVERIFY(!appLock::enabled(other));

    // Only the times offered; anything else is the default.
    appLock::store(kAccount, true, 0);
    QCOMPARE(appLock::idleMinutes(kAccount), 0);
    appLock::store(kAccount, true, 7);
    QCOMPARE(appLock::idleMinutes(kAccount), appLock::kDefaultIdleMinutes);
    QSettings().setValue(QStringLiteral("appLock/") + kAccount + QStringLiteral("/idleMinutes"), -3);
    QCOMPARE(appLock::idleMinutes(kAccount), appLock::kDefaultIdleMinutes);

    // An id that is not one is never on, and nothing is kept for it.
    appLock::store(QStringLiteral("../x"), true, 5);
    QVERIFY(!appLock::enabled(QStringLiteral("../x")));
    QVERIFY(!QSettings().childGroups().contains(QStringLiteral("..")));

    appLock::forget(kAccount);
    QVERIFY(!appLock::enabled(kAccount));
}

void TestLocalVault::theAppLockWaitsLongerAfterEachWrongPassword() {
    namespace appLock = synapsys::utils::appLock;

    // A few tries cost nothing; then the wait starts at 5 seconds and doubles.
    for (int wrong = 0; wrong <= appLock::kFreeTries; ++wrong) QCOMPARE(appLock::waitSeconds(wrong), 0);
    QCOMPARE(appLock::waitSeconds(appLock::kFreeTries + 1), 5);
    QCOMPARE(appLock::waitSeconds(appLock::kFreeTries + 2), 10);
    QCOMPARE(appLock::waitSeconds(appLock::kFreeTries + 3), 20);

    // Never past the ceiling, however many, and no overflow for absurd counts.
    QCOMPARE(appLock::waitSeconds(appLock::kFreeTries + 20), appLock::kMaxWaitSeconds);
    QCOMPARE(appLock::waitSeconds(1000000), appLock::kMaxWaitSeconds);
    QCOMPARE(appLock::waitSeconds(-5), 0);
    int last = 0;
    for (int wrong = 0; wrong < 200; ++wrong) {
        QVERIFY(appLock::waitSeconds(wrong) >= last);
        last = appLock::waitSeconds(wrong);
    }
}

QTEST_APPLESS_MAIN(TestLocalVault)
#include "tst_localvault.moc"
