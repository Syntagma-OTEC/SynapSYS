/**
 * @file tst_deviceidentity.cpp
 * @brief This device's id, name and platform, and the account's sync and code keys: made once,
 *        sealed, renamed, replaced and imported only forward.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <sodium.h>

#include "src/network/AccountKeys.h"
#include "src/network/DeviceIdentity.h"
#include "src/network/LocalVault.h"
#include "src/network/SecureProtocol.h"

#include <QJsonDocument>
#include <QJsonObject>

using synapsys::network::AccountKeys;
using synapsys::network::DeviceIdentity;
using synapsys::network::LocalVault;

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
        QVERIFY(LocalVault::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        LocalVault::eraseAccount(kAccount);
        master_ = randomKey();
    }

    void madeOnceAndSealed() {
        QVERIFY(!DeviceIdentity::exists(kAccount));
        const DeviceIdentity::Device d = DeviceIdentity::loadOrCreate(kAccount, master_);
        QVERIFY(d.isValid());
        QVERIFY(LocalVault::isDeviceId(d.deviceId));
        QVERIFY(DeviceIdentity::isPlatform(d.platform));
        QCOMPARE(d.platform, DeviceIdentity::currentPlatform());
#ifdef Q_OS_LINUX
        QCOMPARE(d.platform, QStringLiteral("linux"));
#endif

        // The same one every time after.
        QCOMPARE(DeviceIdentity::loadOrCreate(kAccount, master_).deviceId, d.deviceId);
        QCOMPARE(DeviceIdentity::load(kAccount, master_).deviceId, d.deviceId);

        // Nothing of it in the clear.
        QFile f(LocalVault::dataDir() + QStringLiteral("/dm_device_%1.json").arg(kAccount));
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
        const QByteArray sig = d.signHello(serverKey, QStringLiteral("42"), nonce);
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
        QVERIFY(d.signHello(serverKey, QStringLiteral("42"), QByteArray()).isEmpty());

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
        LocalVault::writeJsonAtomically(LocalVault::dataDir() + QStringLiteral("/dm_device_%1.json").arg(kAccount),
                                        LocalVault::seal(master_, plain));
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

    void randomIdsAreShaped() {
        const QString a = DeviceIdentity::randomHexId(), b = DeviceIdentity::randomHexId();
        QVERIFY(a != b);
        QVERIFY(LocalVault::isDeviceId(a));
        QVERIFY(!LocalVault::isDeviceId(a.toUpper()));
        QVERIFY(!LocalVault::isDeviceId(a.left(31)));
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
