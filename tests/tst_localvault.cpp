/**
 * @file tst_localvault.cpp
 * @brief The master key, and the password change that used to destroy it.
 *
 * The bug this file exists for: every local DM store used to be sealed under
 * Argon2id(storage secret), so changing the password left the identity, every
 * session key and every stored message unreadable, with nothing to re-seal
 * them. passwordChangeKeepsStoresReadable is the regression test - it is
 * deliberately written end-to-end, through a real DmSessionStore file, because
 * a test of LocalVault alone would have passed against the old code too.
 *
 * Argon2id at INTERACTIVE limits costs ~100ms per derivation, and unlock()
 * does one per attempt, so these cases are slower than the rest of the suite.
 * That cost is the reason the stores no longer derive per file.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <stdexcept>
#include <sodium.h>

#include "src/utils/LoginCredential.h"
#include "src/network/LocalVault.h"
#include "src/network/DmSessionStore.h"
#include "src/utils/DmRatchet.h"

using synapsys::network::LocalVault;
using synapsys::network::DmSessionStore;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F90");
    const QString kPeer    = QStringLiteral("7007");
    const QString kSecret  = QStringLiteral("secret-a");
    const QString kSecret2 = QStringLiteral("secret-b");
    const QString kSecret3 = QStringLiteral("secret-c");

    /** @brief Eight codes in the shape the server issues: XXXXX-XXXXX, base32. */
    QStringList backupCodes() {
        return {
            QStringLiteral("ABCDE-FGHIJ"), QStringLiteral("KLMNO-PQRST"),
            QStringLiteral("UVWXY-Z2345"), QStringLiteral("67ABC-DEFGH"),
            QStringLiteral("IJKLM-NOPQR"), QStringLiteral("STUVW-XYZ23"),
            QStringLiteral("45678-ABCDE"), QStringLiteral("FGHIJ-KLMNO"),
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

    /** @brief Seals @p plaintext the way the stores did before the vault existed. */
    QJsonObject legacySeal(const QString& secret, const QByteArray& plaintext) {
        QByteArray salt(crypto_pwhash_SALTBYTES, 0);
        randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));

        QByteArray key(crypto_secretbox_KEYBYTES, 0);
        const QByteArray secretBytes = secret.toUtf8();
        if (crypto_pwhash(
                reinterpret_cast<unsigned char*>(key.data()), key.size(),
                secretBytes.constData(), secretBytes.size(),
                reinterpret_cast<const unsigned char*>(salt.constData()),
                crypto_pwhash_OPSLIMIT_INTERACTIVE,
                crypto_pwhash_MEMLIMIT_INTERACTIVE,
                crypto_pwhash_ALG_DEFAULT) != 0) {
            return QJsonObject();
        }

        QByteArray nonce(crypto_secretbox_NONCEBYTES, 0);
        randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));

        QByteArray cipher(plaintext.size() + crypto_secretbox_MACBYTES, 0);
        crypto_secretbox_easy(
            reinterpret_cast<unsigned char*>(cipher.data()),
            reinterpret_cast<const unsigned char*>(plaintext.constData()), plaintext.size(),
            reinterpret_cast<const unsigned char*>(nonce.constData()),
            reinterpret_cast<const unsigned char*>(key.constData()));

        QJsonObject obj;
        obj["salt"]   = QString::fromLatin1(salt.toBase64());
        obj["nonce"]  = QString::fromLatin1(nonce.toBase64());
        obj["cipher"] = QString::fromLatin1(cipher.toBase64());
        return obj;
    }

    QJsonObject readFile(const QString& path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return QJsonObject();
        return QJsonDocument::fromJson(f.readAll()).object();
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
    void rekeyPreservesTheMasterKey();
    void rekeyWithWrongCurrentSecretThrows();
    void rekeyLeavesTheFileIntactWhenItThrows();

    void passwordChangeKeepsStoresReadable();

    void backupCodeSecretIsNormalisedAndSeparated();
    void aCurrentBackupCodeOpensItsWrapHoweverItIsTyped();
    void aVaultRecordsTheServerItBelongsTo();
    void backupCodeRecoveryKeepsStoresReadable();
    void backupCodeWrapsSurviveAPasswordChange();
    void aUsedBackupCodeStopsWorking();
    void wrongBackupCodeThrowsAndChangesNothing();
    void regeneratingCodesReplacesEveryWrap();
    void purgeRemovesTheVaultAndEveryStoreFile();

    void sessionHistoryFlagsRoundTrip();
    void aSessionFromBeforeHistorySwitchingKeepsItsMode();

    void migratesLegacyStoreFiles();
    void legacyFilesTryEverySecretBeforeGivingUp();
    void discardsLegacyFilesSealedUnderALostSecret();
    void unopenableVaultResetsAndReportsIt();
    void anAccountIdThatCouldBeAPathIsRefused();
    void purgeTouchesNothingOutsideTheDataDirectory();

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
    for (const QString& name : dir.entryList({QStringLiteral("dm_*")}, QDir::Files))
        QFile::remove(dir.absoluteFilePath(name));
}

void TestLocalVault::anAccountIdThatCouldBeAPathIsRefused() {
    // The id becomes part of file names; one with a separator in it would
    // name files somewhere else.
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, LocalVault::unlock(QStringLiteral("../etc"), kSecret));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, LocalVault::unlock(QStringLiteral("a/b"), kSecret));
    QVERIFY_THROWS_EXCEPTION(std::invalid_argument, LocalVault::unlock(QString(), kSecret));
    QVERIFY(LocalVault::isAccountId(QStringLiteral("0123456789ABCDEF0123456789ABCDEF")));
    QVERIFY(!LocalVault::isAccountId(QStringLiteral("0123456789ABCDEF0123456789ABCDEF.json")));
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
    QVERIFY(!envelope.contains("salt"));   // nothing is stretched any more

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

    const auto first = LocalVault::unlock(kAccount, kSecret);
    QCOMPARE(first.masterKey.size(), int(crypto_secretbox_KEYBYTES));
    QCOMPARE(first.reset, false);
    QVERIFY(LocalVault::exists(kAccount));

    const auto second = LocalVault::unlock(kAccount, kSecret);
    QCOMPARE(second.masterKey, first.masterKey);
    QCOMPARE(second.reset, false);
}

void TestLocalVault::rekeyPreservesTheMasterKey() {
    const QByteArray before = LocalVault::unlock(kAccount, kSecret).masterKey;

    LocalVault::rekey(kAccount, kSecret, kSecret2);

    const auto after = LocalVault::unlock(kAccount, kSecret2);
    QCOMPARE(after.reset, false);
    QCOMPARE(after.masterKey, before);   // the point of the whole design
}

void TestLocalVault::rekeyWithWrongCurrentSecretThrows() {
    LocalVault::unlock(kAccount, kSecret);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::rekey(kAccount, QStringLiteral("not-the-secret"), kSecret2));
}

void TestLocalVault::rekeyLeavesTheFileIntactWhenItThrows() {
    const QByteArray before = LocalVault::unlock(kAccount, kSecret).masterKey;

    try {
        LocalVault::rekey(kAccount, QStringLiteral("not-the-secret"), kSecret2);
        QFAIL("rekey should have thrown");
    } catch (const std::runtime_error&) {
        // expected
    }

    // A failed rekey must not have rewritten the wrap: the original secret
    // still opens the vault, and to the same key.
    const auto after = LocalVault::unlock(kAccount, kSecret);
    QCOMPARE(after.reset, false);
    QCOMPARE(after.masterKey, before);
}

// --- The regression test ---

void TestLocalVault::passwordChangeKeepsStoresReadable() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;

    const auto ratchet = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, masterKey, ratchet, /*ephemeral=*/false);

    // The user changes their password. Only the vault is rewritten.
    LocalVault::rekey(kAccount, kSecret, kSecret2);

    // Next login, new password.
    const auto reopened = LocalVault::unlock(kAccount, kSecret2);
    QCOMPARE(reopened.reset, false);
    QCOMPARE(reopened.discarded, 0);

    const DmSessionStore::Session loaded =
        DmSessionStore::load(kAccount, kPeer, reopened.masterKey);
    QCOMPARE(loaded.ratchet.rootKey,      ratchet.rootKey);
    QCOMPARE(loaded.ratchet.sendChainKey,  ratchet.sendChainKey);
    QCOMPARE(loaded.ephemeral(), false);
}

// --- Backup-code wraps - the path that preserves data ---

void TestLocalVault::backupCodeSecretIsNormalisedAndSeparated() {
    const QString canonical = LocalVault::backupCodeSecret(QStringLiteral("ABCDE-FGHIJ"));

    // RecoveryForm sends trimmed().toUpper(); typing it any other way must
    // still open the wrap, or the everyday recovery path breaks on a stray
    // space.
    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("  abcde-fghij  ")), canonical);
    QCOMPARE(LocalVault::backupCodeSecret(QStringLiteral("AbCdE-fGhIj")), canonical);

    QVERIFY(LocalVault::backupCodeSecret(QStringLiteral("KLMNO-PQRST")) != canonical);

    // Domain-separated: not a bare hash of the code.
    QCOMPARE(canonical.size(), 64);
    QVERIFY(canonical != QString::fromLatin1(
        QCryptographicHash::hash(QByteArrayLiteral("ABCDE-FGHIJ"),
                                 QCryptographicHash::Sha256).toHex()));
}

void TestLocalVault::aVaultRecordsTheServerItBelongsTo() {
    const QByteArray serverA(crypto_sign_PUBLICKEYBYTES, '\x0a'), serverB(crypto_sign_PUBLICKEYBYTES, '\x0b');
    const QString tagA = LocalVault::serverTag(serverA);
    QCOMPARE(tagA.size(), 32);
    QVERIFY(tagA != LocalVault::serverTag(serverB));
    QVERIFY(LocalVault::serverTag(QByteArray(31, '\x0a')).isEmpty());

    LocalVault::unlock(kAccount, kSecret);
    QVERIFY(LocalVault::boundServer(kAccount).isEmpty());          // from before servers were recorded
    LocalVault::bindToServer(kAccount, tagA);
    QCOMPARE(LocalVault::boundServer(kAccount), tagA);
    // Still opens as before: the record is beside the wraps, not in them.
    QCOMPARE(LocalVault::unlock(kAccount, kSecret).reset, false);
    QCOMPARE(LocalVault::boundServer(kAccount), tagA);
    // No vault, nothing to bind.
    QVERIFY(LocalVault::boundServer(QStringLiteral("00000000000000000000000000000000")).isEmpty());
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, LocalVault::bindToServer(QStringLiteral("00000000000000000000000000000000"), tagA));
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

    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    QStringList codes = synapsys::auth::newBackupCodes();
    LocalVault::setBackupCodeWraps(kAccount, masterKey, codes);
    LocalVault::recoverWithBackupCode(kAccount, codes.at(5).toLower().remove(u'-'), kSecret2);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2).masterKey, masterKey);
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), synapsys::auth::kBackupCodeCount - 1);
}

void TestLocalVault::backupCodeRecoveryKeepsStoresReadable() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;

    const auto ratchet = freshRatchetState();
    DmSessionStore::store(kAccount, kPeer, masterKey, ratchet, /*ephemeral=*/false);
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 8);

    // The user is locked out and recovers with one code. The old password is
    // gone and never presented again.
    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("uvwxy-z2345"), kSecret2);

    const auto reopened = LocalVault::unlock(kAccount, kSecret2);
    QCOMPARE(reopened.reset, false);
    QCOMPARE(reopened.discarded, 0);
    QCOMPARE(reopened.masterKey, masterKey);

    // The conversation survived. This is the whole feature.
    QCOMPARE(DmSessionStore::load(kAccount, kPeer, reopened.masterKey).ratchet.rootKey, ratchet.rootKey);
}

void TestLocalVault::backupCodeWrapsSurviveAPasswordChange() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    // An ordinary password change must leave the backup wraps alone, or codes
    // would only work until the first time someone changed their password.
    LocalVault::rekey(kAccount, kSecret, kSecret2);
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 8);

    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCDE-FGHIJ"), kSecret3);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret3).masterKey, masterKey);
}

void TestLocalVault::aUsedBackupCodeStopsWorking() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCDE-FGHIJ"), kSecret2);
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 7);

    // The server consumed that code, so its wrap must be gone too - otherwise a
    // spent code written on a discarded piece of paper still opens the vault.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCDE-FGHIJ"), kSecret3));

    // A different, unused code still works.
    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("KLMNO-PQRST"), kSecret3);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret3).masterKey, masterKey);
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 6);
}

void TestLocalVault::wrongBackupCodeThrowsAndChangesNothing() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ZZZZZ-ZZZZZ"), kSecret2));

    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 8);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret).masterKey, masterKey);
}

void TestLocalVault::regeneratingCodesReplacesEveryWrap() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    const QStringList fresh = {QStringLiteral("NEWAA-BBBCC"), QStringLiteral("NEWDD-EEEFF")};
    LocalVault::setBackupCodeWraps(kAccount, masterKey, fresh);

    // Regenerating invalidates the old codes server-side, so their wraps must
    // go with them rather than accumulating.
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 2);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("ABCDE-FGHIJ"), kSecret2));

    LocalVault::recoverWithBackupCode(kAccount, QStringLiteral("NEWAA-BBBCC"), kSecret2);
    QCOMPARE(LocalVault::unlock(kAccount, kSecret2).masterKey, masterKey);
}

// --- purge - the path that destroys data, on purpose ---

void TestLocalVault::sessionHistoryFlagsRoundTrip() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;

    // Mid-switch: this side has started keeping what it sends, the peer's
    // marker has not arrived yet.
    DmSessionStore::Session s;
    s.ratchet = freshRatchetState();
    s.keepOutgoing = true;
    s.keepIncoming = false;
    s.agreedMode = QStringLiteral("on");
    DmSessionStore::store(kAccount, kPeer, masterKey, s);

    const DmSessionStore::Session loaded = DmSessionStore::load(kAccount, kPeer, masterKey);
    QCOMPARE(loaded.keepOutgoing, true);
    QCOMPARE(loaded.keepIncoming, false);
    QCOMPARE(loaded.agreedMode, QStringLiteral("on"));
    QVERIFY(loaded.ephemeral());

    // The one-flag overload sets both directions.
    DmSessionStore::store(kAccount, kPeer, masterKey, s.ratchet, /*ephemeral=*/true);
    const DmSessionStore::Session single = DmSessionStore::load(kAccount, kPeer, masterKey);
    QCOMPARE(single.keepOutgoing, false);
    QCOMPARE(single.keepIncoming, false);
    QVERIFY(single.agreedMode.isEmpty());
}

void TestLocalVault::aSessionFromBeforeHistorySwitchingKeepsItsMode() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;

    // Written the way it was before history could change mid-conversation:
    // one "ephemeral" flag and nothing else.
    for (bool ephemeral : { true, false }) {
        QJsonObject plain;
        plain["ratchet"] = synapsys::crypto::DmRatchet::toJson(freshRatchetState());
        plain["ephemeral"] = ephemeral;
        QJsonObject sealed = LocalVault::seal(masterKey, QJsonDocument(plain).toJson(QJsonDocument::Compact));
        sealed["v"] = DmSessionStore::kFormatVersion;
        LocalVault::writeJsonAtomically(LocalVault::dataDir() + "/dm_session_" + kAccount + "_" + kPeer + ".json", sealed);

        const DmSessionStore::Session loaded = DmSessionStore::load(kAccount, kPeer, masterKey);
        QCOMPARE(loaded.keepOutgoing, !ephemeral);
        QCOMPARE(loaded.keepIncoming, !ephemeral);
        QCOMPARE(loaded.ephemeral(), ephemeral);
    }
}

void TestLocalVault::purgeRemovesTheVaultAndEveryStoreFile() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    DmSessionStore::store(kAccount, kPeer, masterKey, freshRatchetState(), false);
    LocalVault::setBackupCodeWraps(kAccount, masterKey, backupCodes());

    const QString sessionPath = LocalVault::dataDir() + "/dm_session_" + kAccount + "_" + kPeer + ".json";
    QVERIFY(QFile::exists(sessionPath));
    QVERIFY(LocalVault::exists(kAccount));

    // Seed-phrase recovery. The account comes back, the DM material does not.
    const int removed = LocalVault::purge(kAccount);
    QCOMPARE(removed, 2);                       // the session file and the vault
    QVERIFY(!QFile::exists(sessionPath));
    QVERIFY(!LocalVault::exists(kAccount));
    QCOMPARE(LocalVault::backupCodeWrapCount(kAccount), 0);

    // And the next login starts cleanly rather than reporting a reset.
    const auto fresh = LocalVault::unlock(kAccount, kSecret2);
    QCOMPARE(fresh.reset, false);
    QCOMPARE(fresh.discarded, 0);
    QVERIFY(fresh.masterKey != masterKey);
}

// --- Migration off the pre-vault format ---

void TestLocalVault::migratesLegacyStoreFiles() {
    const QString path = LocalVault::dataDir() + "/dm_identity_" + kAccount + ".json";
    const QByteArray secretPart = QByteArrayLiteral("private-key-material");

    QJsonObject legacy = legacySeal(kSecret, secretPart);
    QVERIFY(!legacy.isEmpty());
    legacy["dhPublicKey"] = QStringLiteral("cleartext-stays");   // not part of the envelope
    LocalVault::writeJsonAtomically(path, legacy);

    const auto unlocked = LocalVault::unlock(kAccount, kSecret);
    QCOMPARE(unlocked.reset, false);
    QCOMPARE(unlocked.discarded, 0);

    const QJsonObject migrated = readFile(path);
    QVERIFY(!migrated.contains("salt"));                                   // rewritten
    QCOMPARE(migrated["dhPublicKey"].toString(), QStringLiteral("cleartext-stays"));
    QCOMPARE(LocalVault::open(unlocked.masterKey, migrated), secretPart);  // same plaintext
}

void TestLocalVault::discardsLegacyFilesSealedUnderALostSecret() {
    const QString path = LocalVault::dataDir() + "/dm_session_" + kAccount + "_" + kPeer + ".json";

    // Sealed under a password the user has since changed away from.
    LocalVault::writeJsonAtomically(path, legacySeal(QStringLiteral("forgotten"), QByteArrayLiteral("{}")));
    QVERIFY(QFile::exists(path));

    const auto unlocked = LocalVault::unlock(kAccount, kSecret);
    QCOMPARE(unlocked.reset, false);      // the vault itself was fine, it just did not exist yet
    QCOMPARE(unlocked.discarded, 1);
    QVERIFY(!QFile::exists(path));
    // Set aside, not deleted: still sealed, for whoever has that password.
    const QStringList aside = QDir(LocalVault::dataDir()).entryList(
        { QStringLiteral("dm_session_%1_%2.json.unreadable-*").arg(kAccount, kPeer) }, QDir::Files);
    QCOMPARE(aside.size(), 1);
}

void TestLocalVault::legacyFilesTryEverySecretBeforeGivingUp() {
    // One file under the current secret and one under the legacy one: the
    // second is not lost to having been tried with the first secret first.
    const QString current = LocalVault::dataDir() + "/dm_identity_" + kAccount + ".json";
    const QString legacy = LocalVault::dataDir() + "/dm_prekeys_" + kAccount + ".json";
    LocalVault::writeJsonAtomically(current, legacySeal(kSecret, QByteArrayLiteral("current-part")));
    LocalVault::writeJsonAtomically(legacy, legacySeal(kSecret2, QByteArrayLiteral("legacy-part")));

    const auto unlocked = LocalVault::unlock(kAccount, kSecret, kSecret2);
    QCOMPARE(unlocked.reset, false);
    QCOMPARE(unlocked.discarded, 0);
    QCOMPARE(LocalVault::open(unlocked.masterKey, readFile(current)), QByteArrayLiteral("current-part"));
    QCOMPARE(LocalVault::open(unlocked.masterKey, readFile(legacy)), QByteArrayLiteral("legacy-part"));
}

void TestLocalVault::unopenableVaultResetsAndReportsIt() {
    const QByteArray masterKey = LocalVault::unlock(kAccount, kSecret).masterKey;
    DmSessionStore::store(kAccount, kPeer, masterKey, freshRatchetState(), false);

    const QString sessionPath = LocalVault::dataDir() + "/dm_session_" + kAccount + "_" + kPeer + ".json";
    QVERIFY(QFile::exists(sessionPath));

    // The password was changed on another device: this one now logs in with a
    // secret that opens nothing here.
    const auto unlocked = LocalVault::unlock(kAccount, kSecret2);
    QCOMPARE(unlocked.reset, true);
    QCOMPARE(unlocked.discarded, 1);
    QVERIFY(!QFile::exists(sessionPath));
    QCOMPARE(unlocked.masterKey.size(), int(crypto_secretbox_KEYBYTES));
    QVERIFY(unlocked.masterKey != masterKey);

    // Set aside, not deleted: the old material is still there under a dated
    // suffix, still sealed, for whoever has the password that opens it.
    const QStringList aside = QDir(LocalVault::dataDir()).entryList(
        { QStringLiteral("dm_session_%1_%2.json.unreadable-*").arg(kAccount, kPeer) }, QDir::Files);
    QCOMPARE(aside.size(), 1);
    QVERIFY(QFile::exists(LocalVault::dataDir() + "/" + aside.first()));

    // And the fresh vault is usable from here on.
    const auto again = LocalVault::unlock(kAccount, kSecret2);
    QCOMPARE(again.reset, false);
    QCOMPARE(again.masterKey, unlocked.masterKey);
}

QTEST_APPLESS_MAIN(TestLocalVault)
#include "tst_localvault.moc"
