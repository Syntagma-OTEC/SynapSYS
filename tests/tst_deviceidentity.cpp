/**
 * @file tst_deviceidentity.cpp
 * @brief This device's id, name and platform, and the account's sync and code keys: made once,
 *        sealed, renamed, replaced and imported only forward.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <sodium.h>

#include "src/vault/AccountKeys.h"
#include "src/crypto/DeviceIdentity.h"
#include "src/sync/LinkTransfer.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/vault/SealedFiles.h"
#include "src/shared/SecureProtocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

using synapsys::network::AccountKeys;
using synapsys::network::DeviceIdentity;
using synapsys::network::LinkTransfer;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;
using synapsys::network::SealedFiles;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F92");

    QByteArray randomKey() {
        QByteArray k(32, '\0');
        randombytes_buf(k.data(), 32);
        return k;
    }
}

class TestDeviceIdentity : public QObject {
    Q_OBJECT

    QByteArray master_;

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_deviceidentity"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        LocalVault::eraseAccount(kAccount);
        master_ = randomKey();
    }

    void madeOnceAndSealed() {
        QVERIFY(!DeviceIdentity::exists(kAccount));
        const DeviceIdentity::Device d = DeviceIdentity::loadOrCreate(kAccount, master_);
        QVERIFY(d.isValid());
        QVERIFY(synapsys::model::ids::isDeviceId(d.deviceId));
        QVERIFY(DeviceIdentity::isPlatform(d.platform));
        QCOMPARE(d.platform, DeviceIdentity::currentPlatform());
#ifdef Q_OS_LINUX
        QCOMPARE(d.platform, QStringLiteral("linux"));
#endif

        // The same one every time after.
        QCOMPARE(DeviceIdentity::loadOrCreate(kAccount, master_).deviceId, d.deviceId);
        QCOMPARE(DeviceIdentity::load(kAccount, master_).deviceId, d.deviceId);

        // Nothing of it in the clear.
        QFile f(AccountFiles::dataDir() + QStringLiteral("/dm_device_%1.json").arg(kAccount));
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY(!f.readAll().contains(d.deviceId.toLatin1()));
    }

    void anotherKeyNeverMakesANewDevice() {
        const QString id = DeviceIdentity::loadOrCreate(kAccount, master_).deviceId;
        QVERIFY(!DeviceIdentity::loadOrCreate(kAccount, randomKey()).isValid());
        QCOMPARE(DeviceIdentity::load(kAccount, master_).deviceId, id);
    }

    void renamed() {
        const QString id = DeviceIdentity::loadOrCreate(kAccount, master_).deviceId;
        QVERIFY(DeviceIdentity::setName(kAccount, master_, QStringLiteral("  Work\nlaptop") + QChar(0x202E) + QStringLiteral(" ")));
        const DeviceIdentity::Device d = DeviceIdentity::load(kAccount, master_);
        QCOMPARE(d.deviceId, id);
        QCOMPARE(d.name, QStringLiteral("Work laptop"));

        QVERIFY(DeviceIdentity::setName(kAccount, master_, QString(100, QLatin1Char('x'))));
        QCOMPARE(DeviceIdentity::load(kAccount, master_).name.size(), DeviceIdentity::kMaxNameLength);
        QVERIFY(!DeviceIdentity::setName(QStringLiteral("nope"), master_, QStringLiteral("x")));
    }

    void idIsTheHashOfTheKey() {
        const DeviceIdentity::Device d = DeviceIdentity::loadOrCreate(kAccount, master_);
        QCOMPARE(d.signPublicKey.size(), int(crypto_sign_PUBLICKEYBYTES));
        QCOMPARE(d.signSecretKey.size(), int(crypto_sign_SECRETKEYBYTES));

        // BLAKE2b-128, no key, over the tag and the key, worked out here on its own.
        const QByteArray input = QByteArrayLiteral("SynapSYS/dm/device-id/v1") + d.signPublicKey;
        unsigned char out[16];
        crypto_generichash(out, sizeof(out), reinterpret_cast<const unsigned char*>(input.constData()),
                           static_cast<unsigned long long>(input.size()), nullptr, 0);
        QCOMPARE(d.deviceId, QString::fromLatin1(QByteArray(reinterpret_cast<const char*>(out), sizeof(out)).toHex()));
        QCOMPARE(DeviceIdentity::deviceIdFor(d.signPublicKey), d.deviceId);

        // The vector the server checks against: bytes 00..1f.
        QByteArray counting(32, '\0');
        for (int i = 0; i < 32; ++i) counting[i] = char(i);
        QCOMPARE(DeviceIdentity::deviceIdFor(counting), QStringLiteral("d5a98daf260cd8446590e131e7eca535"));
        QVERIFY(DeviceIdentity::deviceIdFor(d.signPublicKey.left(31)).isEmpty());

        // The key comes back with the file.
        const DeviceIdentity::Device again = DeviceIdentity::load(kAccount, master_);
        QCOMPARE(again.signPublicKey, d.signPublicKey);
        QCOMPARE(again.signSecretKey, d.signSecretKey);

        // An id the key does not name is no device.
        DeviceIdentity::Device other = d;
        other.deviceId = DeviceIdentity::randomHexId();
        QVERIFY(!other.isValid());
    }

    void helloSignatureVerifies() {
        const DeviceIdentity::Device d = DeviceIdentity::loadOrCreate(kAccount, master_);
        const QByteArray serverKey = randomKey();
        const QByteArray nonce = randomKey();
        const QByteArray sig = d.signHello(serverKey, 42, nonce);
        QCOMPARE(sig.size(), int(crypto_sign_BYTES));

        const QByteArray message = synapsys::network::deviceHelloMessage(serverKey, "42", d.deviceId.toLatin1(), nonce);
        QCOMPARE(crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                             reinterpret_cast<const unsigned char*>(message.constData()),
                                             static_cast<unsigned long long>(message.size()),
                                             reinterpret_cast<const unsigned char*>(d.signPublicKey.constData())), 0);

        // Another nonce, another message.
        const QByteArray other = synapsys::network::deviceHelloMessage(serverKey, "42", d.deviceId.toLatin1(), randomKey());
        QVERIFY(crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(sig.constData()),
                                            reinterpret_cast<const unsigned char*>(other.constData()),
                                            static_cast<unsigned long long>(other.size()),
                                            reinterpret_cast<const unsigned char*>(d.signPublicKey.constData())) != 0);

        // No nonce, no signature.
        QVERIFY(d.signHello(serverKey, 42, QByteArray()).isEmpty());

        DeviceIdentity::Device wiped = d;
        wiped.wipeSecret();
        QVERIFY(wiped.signSecretKey.isEmpty());
        QCOMPARE(DeviceIdentity::load(kAccount, master_).signSecretKey, d.signSecretKey);
    }

    void aFileFromBeforeDeviceKeysIsReplaced() {
        // A random id and no key, as 17d-1 builds wrote it.
        const QString oldId = DeviceIdentity::randomHexId();
        const QByteArray plain = QJsonDocument(QJsonObject{ {"deviceId", oldId}, {"name", "Old laptop"},
                                                            {"platform", "linux"} }).toJson(QJsonDocument::Compact);
        SealedFiles::writeJsonAtomically(AccountFiles::dataDir() + QStringLiteral("/dm_device_%1.json").arg(kAccount),
                                        SealedFiles::seal(master_, plain));
        QVERIFY(DeviceIdentity::exists(kAccount));
        QVERIFY(!DeviceIdentity::load(kAccount, master_).isValid());

        bool renewed = false;
        const DeviceIdentity::Device d = DeviceIdentity::loadOrCreate(kAccount, master_, &renewed);
        QVERIFY(renewed);
        QVERIFY(d.isValid());
        QVERIFY(d.deviceId != oldId);
        QCOMPARE(d.name, QStringLiteral("Old laptop"));

        // Kept from then on.
        renewed = true;
        QCOMPARE(DeviceIdentity::loadOrCreate(kAccount, master_, &renewed).deviceId, d.deviceId);
        QVERIFY(!renewed);
    }

    // Keys that do not pair, as a later client or a damaged file may hold: never replaced by a new device.
    void aFileWithKeysThatDoNotPairStays() {
        const QString path = AccountFiles::dataDir() + QStringLiteral("/dm_device_%1.json").arg(kAccount);
        const QByteArray plain = QJsonDocument(QJsonObject{ {"deviceId", DeviceIdentity::randomHexId()},
                                                            {"signPublicKey", QString::fromLatin1(randomKey().toBase64())},
                                                            {"signSecretKey", QString::fromLatin1(randomKey().toBase64())} })
                                     .toJson(QJsonDocument::Compact);
        SealedFiles::writeJsonAtomically(path, SealedFiles::seal(master_, plain));
        const QJsonObject before = SealedFiles::readJson(path);

        bool renewed = false;
        QVERIFY(!DeviceIdentity::loadOrCreate(kAccount, master_, &renewed).isValid());
        QVERIFY(!renewed);
        QCOMPARE(SealedFiles::readJson(path), before);
    }

    // Account keys that do not read keep their ring: neither a new pair nor an imported one is written over them.
    void unreadableAccountKeysAreLeftAsTheyAre() {
        AccountKeys::Keys v1 = AccountKeys::create(kAccount, master_);
        const QString path = AccountFiles::dataDir() + QStringLiteral("/dm_account_keys_%1.json").arg(kAccount);
        QJsonObject later = SealedFiles::readJson(path);
        later[QStringLiteral("format")] = SealedFiles::kSealedFormat + 1;
        SealedFiles::writeJsonAtomically(path, later);

        AccountKeys::Keys v2 = v1;
        v2.version = 2;
        v2.sk = randomKey();
        v2.ck = randomKey();
        QVERIFY(!AccountKeys::install(kAccount, master_, v2));
        QVERIFY(!AccountKeys::import(kAccount, master_, v2));
        QCOMPARE(SealedFiles::readJson(path), later);
    }

    void randomIdsAreShaped() {
        const QString a = DeviceIdentity::randomHexId(), b = DeviceIdentity::randomHexId();
        QVERIFY(a != b);
        QVERIFY(synapsys::model::ids::isDeviceId(a));
        QVERIFY(!synapsys::model::ids::isDeviceId(a.toUpper()));
        QVERIFY(!synapsys::model::ids::isDeviceId(a.left(31)));
    }

    void erasedWithTheAccount() {
        DeviceIdentity::loadOrCreate(kAccount, master_);
        AccountKeys::create(kAccount, master_);
        QVERIFY(LocalVault::holdsAnythingFor(kAccount));
        LocalVault::purge(kAccount);
        QVERIFY(!DeviceIdentity::exists(kAccount));
        QVERIFY(!AccountKeys::exists(kAccount));
    }

    void accountKeysMadeOnce() {
        AccountKeys::Keys k = AccountKeys::create(kAccount, master_);
        QVERIFY(k.isValid());
        QCOMPARE(k.version, 1u);
        QVERIFY(k.sk != k.ck);

        AccountKeys::Keys again = AccountKeys::create(kAccount, master_);
        QCOMPARE(again.sk, k.sk);
        QCOMPARE(again.ck, k.ck);

        const AccountKeys::Keys loaded = AccountKeys::load(kAccount, master_);
        QCOMPARE(loaded.sk, k.sk);
        QVERIFY(!AccountKeys::load(kAccount, randomKey()).isValid());

        k.wipe();
        QVERIFY(k.sk.isEmpty());
    }

    void replacedAtTheListVersion() {
        const AccountKeys::Keys first = AccountKeys::create(kAccount, master_);

        // The version of the list that brought them in, and who still has to say they hold them.
        const QStringList others{ QString(32, QLatin1Char('a')), QString(32, QLatin1Char('b')) };
        const AccountKeys::Keys next = AccountKeys::replace(kAccount, master_, 4, others);
        QCOMPARE(next.version, 4u);
        QVERIFY(next.sk != first.sk && next.ck != first.ck);
        AccountKeys::Keys loaded = AccountKeys::load(kAccount, master_);
        QCOMPARE(loaded.version, 4u);
        QCOMPARE(loaded.unacked, others);

        // Never sent: the wire form carries the keys and the version only.
        QVERIFY(!AccountKeys::toJson(loaded).contains("unacked"));

        // Acknowledged one by one, for that version only.
        QVERIFY(!AccountKeys::acknowledge(kAccount, master_, others.at(0), 3));
        QVERIFY(AccountKeys::acknowledge(kAccount, master_, others.at(0), 4));
        QVERIFY(!AccountKeys::acknowledge(kAccount, master_, others.at(0), 4));
        QCOMPARE(AccountKeys::load(kAccount, master_).unacked, QStringList{ others.at(1) });

        // A list version not above the pair's still moves the pair one up.
        QCOMPARE(AccountKeys::replace(kAccount, master_, 2).version, 5u);

        AccountKeys::remove(kAccount);
        QVERIFY(!AccountKeys::replace(kAccount, master_, 6).isValid());   // nothing to replace
    }

    void importedOnlyForward() {
        const AccountKeys::Keys v1 = AccountKeys::create(kAccount, master_);

        // As the control carries it, and back.
        std::optional<AccountKeys::Keys> parsed = AccountKeys::fromJson(AccountKeys::toJson(v1));
        QVERIFY(parsed);
        QCOMPARE(parsed->sk, v1.sk);
        QVERIFY(AccountKeys::import(kAccount, master_, *parsed));   // the same: fine

        AccountKeys::Keys v3 = v1;
        v3.version = 3;
        v3.sk = QByteArray(32, 'n');
        QVERIFY(AccountKeys::import(kAccount, master_, v3));
        QCOMPARE(AccountKeys::load(kAccount, master_).version, 3u);

        QVERIFY(!AccountKeys::import(kAccount, master_, v1));        // older

        // The same version with other keys: every device settles on the preferred one.
        AccountKeys::Keys forked = v3;
        forked.ck = QByteArray(32, 'f');
        const bool forkWins = AccountKeys::preferred(forked, v3);
        QCOMPARE(AccountKeys::preferred(v3, forked), !forkWins);
        QVERIFY(AccountKeys::import(kAccount, master_, forked));
        QCOMPARE(AccountKeys::load(kAccount, master_).ck, forkWins ? forked.ck : v3.ck);
        QVERIFY(AccountKeys::import(kAccount, master_, v3));
        QCOMPARE(AccountKeys::load(kAccount, master_).ck, forkWins ? forked.ck : v3.ck);

        // A fresh device takes whatever comes.
        AccountKeys::remove(kAccount);
        QVERIFY(AccountKeys::import(kAccount, master_, v1));
    }

    void legacyFileReadsUnchanged() {
        // A 17d-1 file: one pair, no ring.
        const QByteArray sk = randomKey(), ck = randomKey();
        QJsonObject legacy;
        legacy["sk"] = QString::fromLatin1(sk.toBase64());
        legacy["ck"] = QString::fromLatin1(ck.toBase64());
        legacy["version"] = 2;
        legacy["unacked"] = QJsonArray{ QString(32, QLatin1Char('a')) };
        const QString path = AccountFiles::accountFile(QStringLiteral("dm_account_keys_"), kAccount);
        SealedFiles::writeJsonAtomically(path, SealedFiles::seal(master_, QJsonDocument(legacy).toJson(QJsonDocument::Compact)));

        const AccountKeys::Keys loaded = AccountKeys::load(kAccount, master_);
        QVERIFY(loaded.isValid());
        QCOMPARE(loaded.sk, sk);
        QCOMPARE(loaded.ck, ck);
        QCOMPARE(loaded.version, 2u);
        QCOMPARE(loaded.unacked.size(), 1);
        QVERIFY(loaded.ring.isEmpty());
        QCOMPARE(loaded.skFor(2), sk);
        QVERIFY(loaded.skFor(1).isEmpty());

        // Replaced: the old SK moves into the ring.
        const AccountKeys::Keys next = AccountKeys::replace(kAccount, master_, 3);
        QCOMPARE(AccountKeys::load(kAccount, master_).skFor(2), sk);
        QCOMPARE(AccountKeys::load(kAccount, master_).skFor(3), next.sk);
    }

    void keyringKeepsEveryVersion() {
        const AccountKeys::Keys v1 = AccountKeys::create(kAccount, master_);
        const AccountKeys::Keys v4 = AccountKeys::replace(kAccount, master_, 4);
        const AccountKeys::Keys v5 = AccountKeys::replace(kAccount, master_, 2);
        QCOMPARE(v5.version, 5u);

        AccountKeys::Keys held = AccountKeys::load(kAccount, master_);
        QCOMPARE(held.version, 5u);
        QCOMPARE(held.ring.size(), 2);
        QCOMPARE(held.ring.at(0).version, 4u);   // newest first
        QCOMPARE(held.skFor(5), v5.sk);
        QCOMPARE(held.skFor(4), v4.sk);
        QCOMPARE(held.skFor(1), v1.sk);
        QVERIFY(held.skFor(2).isEmpty());

        // Acknowledging and the unacked list keep the ring.
        QVERIFY(AccountKeys::setUnacked(kAccount, master_, { QString(32, QLatin1Char('c')) }));
        QCOMPARE(AccountKeys::load(kAccount, master_).skFor(1), v1.sk);

        // The control form carries the current pair only; the file form the ring too.
        QVERIFY(!AccountKeys::toJson(held).contains("ring"));
        const QJsonObject full = AccountKeys::toJson(held, true);
        QCOMPARE(full.value("ring").toArray().size(), 2);
        const std::optional<AccountKeys::Keys> parsed = AccountKeys::fromJson(full);
        QVERIFY(parsed);
        QCOMPARE(parsed->skFor(1), v1.sk);

        // A malformed ring entry is left out, not the pair.
        QJsonObject damaged = full;
        QJsonArray ring = damaged.value("ring").toArray();
        ring.append(QJsonObject{ { "sk", "short" }, { "version", 2 } });
        ring.append(QJsonObject{ { "sk", full.value("sk") }, { "version", 3 } });   // the current SK again
        damaged["ring"] = ring;
        const std::optional<AccountKeys::Keys> lenient = AccountKeys::fromJson(damaged);
        QVERIFY(lenient);
        QCOMPARE(lenient->ring.size(), 2);

        held.wipe();
        QVERIFY(held.ring.isEmpty());
    }

    void importKeepsTheRing() {
        AccountKeys::Keys v1 = AccountKeys::create(kAccount, master_);
        AccountKeys::Keys v3 = v1;
        v3.version = 3;
        v3.sk = randomKey();
        v3.ck = randomKey();
        QVERIFY(AccountKeys::import(kAccount, master_, v3));
        QCOMPARE(AccountKeys::load(kAccount, master_).skFor(1), v1.sk);

        // An older pair is refused as current, but its SK joins the ring.
        AccountKeys::Keys v2 = v1;
        v2.version = 2;
        v2.sk = randomKey();
        QVERIFY(!AccountKeys::import(kAccount, master_, v2));
        AccountKeys::Keys held = AccountKeys::load(kAccount, master_);
        QCOMPARE(held.version, 3u);
        QCOMPARE(held.skFor(2), v2.sk);

        // Two pairs of one version: one is current, both SKs open entries.
        AccountKeys::Keys forked = v3;
        forked.sk = randomKey();
        QVERIFY(AccountKeys::import(kAccount, master_, forked));
        held = AccountKeys::load(kAccount, master_);
        const QList<QByteArray> both = held.sksFor(3);
        QCOMPARE(both.size(), 2);
        QVERIFY(both.contains(v3.sk) && both.contains(forked.sk));
        QCOMPARE(both.first(), held.sk);

        // A newer pair carrying a ring brings it along.
        AccountKeys::Keys v6 = v1;
        v6.version = 6;
        v6.sk = randomKey();
        v6.ring = { AccountKeys::OldSk{ randomKey(), 5 } };
        QVERIFY(AccountKeys::import(kAccount, master_, v6));
        held = AccountKeys::load(kAccount, master_);
        QCOMPARE(held.skFor(5), v6.ring.first().sk);
        QCOMPARE(held.skFor(1), v1.sk);
        QCOMPARE(held.skFor(2), v2.sk);
    }

    void aSiblingsAnswerBringsAMissingSyncKey() {
        // 17d-3 keys-need: a device lacking the SK of version 2 gets the pair with that SK in the ring.
        const QByteArray other = randomKey();
        AccountKeys::Keys sibling = AccountKeys::create(kAccount, master_);
        QVERIFY(sibling.isValid());
        const QByteArray sk1 = sibling.sk;
        AccountKeys::Keys v2 = AccountKeys::replace(kAccount, master_, 2);
        AccountKeys::Keys v3 = AccountKeys::replace(kAccount, master_, 3);
        QCOMPARE(v3.skFor(2), v2.sk);

        // The asking device holds v3 without the older SKs (what its link brought was trimmed).
        const QString asker = QStringLiteral("B1B2C3D4E5F60718293A4B5C6D7E8F95");
        AccountKeys::Keys bare = v3;
        bare.ring.clear();
        QVERIFY(AccountKeys::import(asker, other, bare));
        QVERIFY(AccountKeys::load(asker, other).skFor(2).isEmpty());

        // The answer: the pair, the asked-for version first in its ring, read from its marker form.
        AccountKeys::Keys answer = v3;
        QList<AccountKeys::OldSk> wanted, rest;
        for (const AccountKeys::OldSk& old : answer.ring) (old.version == 2 ? wanted : rest).append(old);
        answer.ring = wanted + rest;
        const auto read = AccountKeys::fromJson(AccountKeys::toJson(answer, true));
        QVERIFY(read);
        QVERIFY(AccountKeys::import(asker, other, *read));
        const AccountKeys::Keys now = AccountKeys::load(asker, other);
        QCOMPARE(now.skFor(2), v2.sk);
        QCOMPARE(now.skFor(1), sk1);
        QCOMPARE(now.sk, v3.sk);
        LocalVault::eraseAccount(asker);
    }

    void linkTransferCarriesTheKeyring() {
        const AccountKeys::Keys v1 = AccountKeys::create(kAccount, master_);
        const AccountKeys::Keys v2 = AccountKeys::replace(kAccount, master_, 2);
        const QString name = QStringLiteral("dm_account_keys_%1.json").arg(kAccount);
        QCOMPARE(LinkTransfer::kindOf(name, kAccount), std::optional<LinkTransfer::Kind>(LinkTransfer::Kind::AccountKeys));

        // The old device sends the opened file; the new one seals it under its own key.
        const std::optional<QJsonObject> opened = LinkTransfer::readStore(kAccount, name, master_);
        QVERIFY(opened);
        const QJsonObject plain = QJsonDocument::fromJson(QByteArray::fromBase64(
            opened->value("$plain").toString().toLatin1())).object();
        QCOMPARE(plain.value("ring").toArray().size(), 1);
        AccountKeys::remove(kAccount);

        const QByteArray newMaster = randomKey();
        QVERIFY(LinkTransfer::writeStore(kAccount, name, *opened, newMaster));
        const AccountKeys::Keys taken = AccountKeys::load(kAccount, newMaster);
        QCOMPARE(taken.version, 2u);
        QCOMPARE(taken.skFor(2), v2.sk);
        QCOMPARE(taken.skFor(1), v1.sk);
    }

    void keysAreReadStrictly() {
        QJsonObject o = AccountKeys::toJson(AccountKeys::create(kAccount, master_));
        QJsonObject bad = o;
        bad["version"] = 0;
        QVERIFY(!AccountKeys::fromJson(bad));
        bad = o;
        bad["version"] = 2.5;
        QVERIFY(!AccountKeys::fromJson(bad));
        bad = o;
        bad["sk"] = QString::fromLatin1(QByteArray(31, 'x').toBase64());
        QVERIFY(!AccountKeys::fromJson(bad));
        bad = o;
        bad["ck"] = QStringLiteral("not base64!");
        QVERIFY(!AccountKeys::fromJson(bad));
        bad = o;
        bad.remove("sk");
        QVERIFY(!AccountKeys::fromJson(bad));
    }
};

QTEST_MAIN(TestDeviceIdentity)
#include "tst_deviceidentity.moc"
