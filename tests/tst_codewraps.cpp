/**
 * @file tst_codewraps.cpp
 * @brief Recovery on any device (17d-3): each code's wrap of the code key, the keyring wrap with the
 *        identity, the answer a code opens, and the successor pair a removal wraps before keeping it.
 */

#include <QtTest>
#include <sodium.h>

#include "src/vault/AccountKeys.h"
#include "src/vault/CodeWraps.h"
#include "src/crypto/DmIdentityService.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/shared/LoginCredential.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using synapsys::network::AccountKeys;
using synapsys::network::DmIdentityService;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;
namespace CodeWraps = synapsys::network::CodeWraps;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F93");
    const quint64 kUser = 42;

    QByteArray randomBytes(int n) {
        QByteArray b(n, '\0');
        randombytes_buf(b.data(), static_cast<size_t>(n));
        return b;
    }

    QByteArray serverKey() {
        static const QByteArray key = randomBytes(crypto_sign_PUBLICKEYBYTES);
        return key;
    }

    DmIdentityService::Identity makeIdentity() {
        DmIdentityService::Identity id;
        id.dhPublicKey = QByteArray(crypto_box_PUBLICKEYBYTES, 0);
        id.dhPrivateKey = QByteArray(crypto_box_SECRETKEYBYTES, 0);
        crypto_box_keypair(reinterpret_cast<unsigned char*>(id.dhPublicKey.data()),
                           reinterpret_cast<unsigned char*>(id.dhPrivateKey.data()));
        id.signPublicKey = QByteArray(crypto_sign_PUBLICKEYBYTES, 0);
        id.signPrivateKey = QByteArray(crypto_sign_SECRETKEYBYTES, 0);
        crypto_sign_keypair(reinterpret_cast<unsigned char*>(id.signPublicKey.data()),
                            reinterpret_cast<unsigned char*>(id.signPrivateKey.data()));
        return id;
    }

    AccountKeys::Keys makeKeys(quint32 version, int ring) {
        AccountKeys::Keys k;
        k.sk = randomBytes(32);
        k.ck = randomBytes(32);
        k.version = version;
        for (int i = 0; i < ring; ++i) k.ring.append({ randomBytes(32), static_cast<quint32>(version - 1 - i) });
        return k;
    }
}

class TestCodeWraps : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_codewraps"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() { LocalVault::eraseAccount(kAccount); }

    void aWrapOpensWithItsCodeHoweverTyped() {
        const QString code = synapsys::auth::newBackupCodes().first();
        const QByteArray ck = randomBytes(32);
        const auto wrap = CodeWraps::wrapCk(code, 3, ck, serverKey(), kUser);
        QVERIFY(wrap);
        QCOMPARE(wrap->salt.size(), CodeWraps::kSaltBytes);
        QCOMPARE(wrap->blob.size(), 24 + 32 + 16);   // what the server takes, exactly

        const auto opened = CodeWraps::openCk(code.toLower().remove(u'-'), *wrap, 3, serverKey(), kUser);
        QVERIFY(opened);
        QCOMPARE(*opened, ck);

        // Through its JSON, as the server stores and hands it back.
        const auto back = CodeWraps::Wrap::fromJson(wrap->toJson());
        QVERIFY(back);
        QCOMPARE(CodeWraps::openCk(code, *back, 3, serverKey(), kUser).value_or(QByteArray()), ck);
    }

    void aWrongCodeOpensNothing() {
        const QStringList codes = synapsys::auth::newBackupCodes();
        const auto wrap = CodeWraps::wrapCk(codes.at(0), 0, randomBytes(32), serverKey(), kUser);
        QVERIFY(wrap);
        QVERIFY(!CodeWraps::openCk(codes.at(1), *wrap, 0, serverKey(), kUser));
        QVERIFY(!CodeWraps::openCk(QStringLiteral("not a code"), *wrap, 0, serverKey(), kUser));
    }

    void anotherSlotServerOrAccountOpensNothing() {
        const QString code = synapsys::auth::newBackupCodes().first();
        const auto wrap = CodeWraps::wrapCk(code, 2, randomBytes(32), serverKey(), kUser);
        QVERIFY(wrap);

        // The slot, the server and the account are in the associated data: moved, it fails.
        QVERIFY(!CodeWraps::openCk(code, *wrap, 1, serverKey(), kUser));
        QVERIFY(!CodeWraps::openCk(code, *wrap, 2, randomBytes(crypto_sign_PUBLICKEYBYTES), kUser));
        QVERIFY(!CodeWraps::openCk(code, *wrap, 2, serverKey(), 43));
        QVERIFY(CodeWraps::openCk(code, *wrap, 2, serverKey(), kUser));
    }

    void theServersVerifierIsNoWrapKey() {
        // The verifier: Argon2id under its fixed salt, no prefix. The wrap key under that same salt differs.
        const QString code = synapsys::auth::newBackupCodes().first();
        const QByteArray fixedSalt("SynapSYS-backup2", 16);
        const QByteArray kek = CodeWraps::kek(code, fixedSalt);
        QCOMPARE(kek.size(), 32);
        QVERIFY(QString::fromLatin1(kek.toHex()) != synapsys::auth::backupCodeVerifier(code));

        // And a wrap made under a salt never opens with the verifier's bytes as its key.
        const auto wrap = CodeWraps::wrapCk(code, 0, randomBytes(32), serverKey(), kUser);
        QVERIFY(wrap);
        QVERIFY(CodeWraps::kek(QStringLiteral("nope"), wrap->salt).isEmpty());
        QVERIFY(CodeWraps::kek(code, QByteArray(8, 'x')).isEmpty());
    }

    void theKeyringOpensUnderItsCodeKeyAndVersion() {
        const AccountKeys::Keys keys = makeKeys(5, 3);
        const DmIdentityService::Identity identity = makeIdentity();
        const QByteArray plain = CodeWraps::keyringPlaintext(keys, &identity);

        const QByteArray blob = CodeWraps::sealKeyring(keys.ck, plain, keys.version, serverKey(), kUser);
        QVERIFY(!blob.isEmpty());

        // Another version or code key: nothing.
        QVERIFY(!CodeWraps::openKeyring(keys.ck, blob, 4, serverKey(), kUser));
        QVERIFY(!CodeWraps::openKeyring(randomBytes(32), blob, 5, serverKey(), kUser));
        QVERIFY(!CodeWraps::openKeyring(keys.ck, blob, 5, serverKey(), 7));

        const auto opened = CodeWraps::openKeyring(keys.ck, blob, 5, serverKey(), kUser);
        QVERIFY(opened);
        auto restored = CodeWraps::parseKeyringPlaintext(*opened);
        QVERIFY(restored);
        QCOMPARE(restored->keys.sk, keys.sk);
        QCOMPARE(restored->keys.ck, keys.ck);
        QCOMPARE(restored->keys.version, 5u);
        QCOMPARE(restored->keys.ring.size(), 3);
        for (int i = 0; i < 3; ++i) QCOMPARE(restored->keys.skFor(keys.ring.at(i).version), keys.ring.at(i).sk);
        QVERIFY(restored->identity);
        QCOMPARE(restored->identity->signPublicKey, identity.signPublicKey);
        QCOMPARE(restored->identity->dhPublicKey, identity.dhPublicKey);
        QCOMPARE(restored->identity->signPrivateKey, identity.signPrivateKey);
        restored->wipe();
        QVERIFY(restored->keys.sk.isEmpty());
    }

    void unackedNeverRidesInTheKeyring() {
        AccountKeys::Keys keys = makeKeys(2, 0);
        keys.unacked = { QString(32, u'a') };
        const QJsonObject obj = QJsonDocument::fromJson(CodeWraps::keyringPlaintext(keys, nullptr)).object();
        QVERIFY(!obj.contains("unacked"));
        QVERIFY(!obj.contains("ident"));

        // Without an identity, the keys still read; the recovering side says NO_IDENT then.
        const auto restored = CodeWraps::parseKeyringPlaintext(CodeWraps::keyringPlaintext(keys, nullptr));

        // Who wrote to the sync log rides along when given (17d-3), and only then.
        QVERIFY(restored && restored->gate.isEmpty());
        const QJsonObject gate{ { "listed", QJsonArray{ QString(32, QLatin1Char('a')) } },
                                { "removed", QJsonObject{ { QString(32, QLatin1Char('a')), 12 } } } };
        const auto withGate = CodeWraps::parseKeyringPlaintext(CodeWraps::keyringPlaintext(keys, nullptr, gate));
        QVERIFY(withGate);
        QCOMPARE(withGate->gate, gate);
        QVERIFY(restored);
        QVERIFY(!restored->identity);
    }

    void anIdentityWhoseHalvesDisagreeIsNotRead() {
        DmIdentityService::Identity a = makeIdentity();
        const DmIdentityService::Identity b = makeIdentity();
        QVERIFY(DmIdentityService::fromJson(DmIdentityService::toJson(a)));

        // The signing key's second half naming another public key.
        a.signPrivateKey = a.signPrivateKey.left(32) + b.signPublicKey;
        QVERIFY(!DmIdentityService::fromJson(DmIdentityService::toJson(a)));
        QVERIFY(!DmIdentityService::fromJson(QJsonObject{ { "dh", "AAAA" }, { "sign", "AAAA" } }));
    }

    void aWholeSetWrapsInTheCodesOrder() {
        const QStringList codes = synapsys::auth::newBackupCodes();
        const AccountKeys::Keys keys = makeKeys(3, 1);
        const DmIdentityService::Identity identity = makeIdentity();

        CodeWraps::Material m;
        m.ck = keys.ck;
        m.ringPlain = CodeWraps::keyringPlaintext(keys, &identity);
        m.version = keys.version;
        m.serverKey = serverKey();
        m.userId = kUser;
        const CodeWraps::Made made = CodeWraps::makeAll(codes, m);
        QVERIFY(made.ok);
        QCOMPARE(made.wraps.size(), CodeWraps::kSlots);

        // Slot i opens with code i only; no salt twice (the server refuses a set with one).
        QSet<QByteArray> salts;
        for (int i = 0; i < CodeWraps::kSlots; ++i) {
            const auto wrap = CodeWraps::Wrap::fromJson(made.wraps.at(i));
            QVERIFY(wrap);
            salts.insert(wrap->salt);
            QCOMPARE(CodeWraps::openCk(codes.at(i), *wrap, i, serverKey(), kUser).value_or(QByteArray()), keys.ck);
        }
        QCOMPARE(salts.size(), CodeWraps::kSlots);
        const auto wrap0 = CodeWraps::Wrap::fromJson(made.wraps.at(0));
        QVERIFY(!CodeWraps::openCk(codes.at(1), *wrap0, 0, serverKey(), kUser));

        const auto ring = CodeWraps::Keyring::fromJson(made.keyring);
        QVERIFY(ring);
        QCOMPARE(ring->version, 3u);
        QVERIFY(CodeWraps::openKeyring(keys.ck, ring->blob, 3, serverKey(), kUser));

        // Seven codes, or no material: nothing is made.
        QVERIFY(!CodeWraps::makeAll(codes.mid(1), m).ok);
        QVERIFY(!CodeWraps::makeAll(codes, CodeWraps::Material{}).ok);
    }

    void anAnswerIsReadStrictly() {
        const QString code = synapsys::auth::newBackupCodes().first();
        const auto wrap = CodeWraps::wrapCk(code, 4, randomBytes(32), serverKey(), kUser);
        QVERIFY(wrap);
        QJsonObject codeWrap = wrap->toJson();
        codeWrap["slot"] = 4;
        QJsonObject answer{ { "status", "success" }, { "codeWrap", codeWrap },
                            { "keyring", CodeWraps::Keyring{ 2, randomBytes(100) }.toJson() },
                            { "admit", QString::fromLatin1(randomBytes(32).toBase64()) } };
        const auto opening = CodeWraps::Opening::fromJson(answer);
        QVERIFY(opening);
        QCOMPARE(opening->slot, 4);
        QCOMPARE(opening->keyring.version, 2u);
        QCOMPARE(opening->admit.size(), 32);

        // A slot out of range, a short admit, no keyring: nothing.
        QJsonObject bad = answer;
        codeWrap["slot"] = 8;
        bad["codeWrap"] = codeWrap;
        QVERIFY(!CodeWraps::Opening::fromJson(bad));
        bad = answer;
        bad["admit"] = QString::fromLatin1(randomBytes(31).toBase64());
        QVERIFY(!CodeWraps::Opening::fromJson(bad));
        bad = answer;
        bad.remove("keyring");
        QVERIFY(!CodeWraps::Opening::fromJson(bad));
        QVERIFY(!CodeWraps::Opening::fromJson(QJsonObject{ { "error", "NO_WRAP" } }));
    }

    void aRemovalsPairIsMadeBeforeItIsKept() {
        const QByteArray master = randomBytes(32);
        AccountKeys::Keys held = AccountKeys::create(kAccount, master);
        QVERIFY(held.isValid());

        // Made, not kept: the file still holds the old pair until install().
        AccountKeys::Keys next = AccountKeys::successor(held, 4);
        QVERIFY(next.isValid());
        QCOMPARE(next.version, 4u);
        QCOMPARE(next.skFor(1), held.sk);
        QCOMPARE(AccountKeys::load(kAccount, master).sk, held.sk);

        QVERIFY(AccountKeys::install(kAccount, master, next));
        const AccountKeys::Keys kept = AccountKeys::load(kAccount, master);
        QCOMPARE(kept.ck, next.ck);
        QCOMPARE(kept.skFor(1), held.sk);

        // Never back: the same or an older pair is not installed over it.
        QVERIFY(!AccountKeys::install(kAccount, master, next));
        QVERIFY(!AccountKeys::install(kAccount, master, held));
    }

    void anOlderPairsRingStillCounts() {
        // 17d-3 (K9): an older pair is not taken, but an SK its ring brings is, and that is said.
        const QByteArray master = randomBytes(32);
        AccountKeys::Keys held = makeKeys(5, 0);
        QVERIFY(AccountKeys::import(kAccount, master, held));

        bool grew = true;
        QVERIFY(AccountKeys::import(kAccount, master, held, &grew));
        QVERIFY(!grew);   // the same pair: nothing new

        AccountKeys::Keys older = makeKeys(4, 2);
        QVERIFY(!AccountKeys::import(kAccount, master, older, &grew));
        QVERIFY(grew);
        const AccountKeys::Keys kept = AccountKeys::load(kAccount, master);
        QCOMPARE(kept.sk, held.sk);
        QCOMPARE(kept.skFor(2), older.ring.at(1).sk);

        // Again: nothing new now.
        QVERIFY(!AccountKeys::import(kAccount, master, older, &grew));
        QVERIFY(!grew);

        // A newer pair: taken, and new.
        QVERIFY(AccountKeys::import(kAccount, master, makeKeys(6, 0), &grew));
        QVERIFY(grew);
    }

    void theSetIdIsTheServers() {
        // 17d-3 (K8): BLAKE2b-256 over the domain, then "b2:" + hex(BLAKE2b-256(verifier bytes)) + newline each.
        QStringList verifiers;
        for (int i = 0; i < CodeWraps::kSlots; ++i) verifiers << QString::fromLatin1(randomBytes(32).toHex());

        QByteArray input = QByteArrayLiteral("SynapSYS/codes/set/v1") + '\0';
        for (const QString& v : verifiers) {
            const QByteArray raw = QByteArray::fromHex(v.toLatin1());
            unsigned char d[32];
            crypto_generichash(d, sizeof(d), reinterpret_cast<const unsigned char*>(raw.constData()), raw.size(), nullptr, 0);
            input += QByteArrayLiteral("b2:") + QByteArray(reinterpret_cast<const char*>(d), 32).toHex() + '\n';
        }
        QByteArray want(32, '\0');
        crypto_generichash(reinterpret_cast<unsigned char*>(want.data()), 32,
                           reinterpret_cast<const unsigned char*>(input.constData()), input.size(), nullptr, 0);
        QCOMPARE(CodeWraps::setIdOf(verifiers), want);

        // Order matters; a verifier that is not 64 lower-case hex characters makes none.
        QStringList swapped = verifiers;
        swapped.swapItemsAt(0, 1);
        QVERIFY(CodeWraps::setIdOf(swapped) != want);
        QStringList upper = verifiers;
        upper[3] = upper[3].toUpper();
        if (upper[3] != verifiers[3]) QVERIFY(CodeWraps::setIdOf(upper).isEmpty());
        QStringList shortOne = verifiers;
        shortOne[0].chop(2);
        QVERIFY(CodeWraps::setIdOf(shortOne).isEmpty());
        QVERIFY(CodeWraps::setIdOf({}).isEmpty());
    }

    void theIdentityIsStoredAsGiven() {
        const QByteArray master = randomBytes(32);
        const DmIdentityService::Identity identity = makeIdentity();
        QVERIFY(DmIdentityService::store(kAccount, master, identity));
        const DmIdentityService::Identity back = DmIdentityService::load(kAccount, master);
        QCOMPARE(back.signPublicKey, identity.signPublicKey);
        QCOMPARE(back.dhPrivateKey, identity.dhPrivateKey);

        DmIdentityService::Identity broken = identity;
        broken.signPublicKey = makeIdentity().signPublicKey;
        QVERIFY(!DmIdentityService::store(kAccount, master, broken));
    }
};

QTEST_GUILESS_MAIN(TestCodeWraps)
#include "tst_codewraps.moc"
