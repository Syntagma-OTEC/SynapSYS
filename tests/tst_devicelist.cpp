/**
 * @file tst_devicelist.cpp
 * @brief The signed device list: signed and verified by the identity key, read strictly, and kept
 *        per person so that an older list is never taken back.
 */

#include <QtTest>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <sodium.h>

#include "src/crypto/DeviceList.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/vault/AccountFiles.h"

using synapsys::network::DeviceList;
using synapsys::network::DmPeerIdentityStore;
using synapsys::network::AccountFiles;
using Status = DeviceList::Update::Status;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F91");
    const QString kUser = QStringLiteral("4242");
    const QString kPeer = QStringLiteral("7007");

    QString dev(char c) { return QString(32, QLatin1Char(c)); }

    QByteArray randomKey() {
        QByteArray k(32, '\0');
        randombytes_buf(k.data(), 32);
        return k;
    }

    struct Ik {
        QByteArray pub = QByteArray(crypto_sign_PUBLICKEYBYTES, 0);
        QByteArray priv = QByteArray(crypto_sign_SECRETKEYBYTES, 0);
        Ik() { crypto_sign_keypair(reinterpret_cast<unsigned char*>(pub.data()), reinterpret_cast<unsigned char*>(priv.data())); }
    };

    DeviceList signedList(const Ik& ik, const QByteArray& server, quint32 version, const QStringList& ids,
                          const QString& user = kUser) {
        DeviceList l;
        l.version = version;
        l.ids = ids;
        if (!l.sign(ik.priv, server, user)) qFatal("could not sign");
        return l;
    }
}

class TestDeviceList : public QObject {
    Q_OBJECT

    QByteArray master_;
    QByteArray server_ = QByteArray(32, 's');

private slots:
    void initTestCase() {
        QVERIFY(sodium_init() >= 0);
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("SynapSYS-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_devicelist"));
        QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
    }

    void init() {
        QDir dir(AccountFiles::dataDir());
        for (const QString& n : dir.entryList({ QStringLiteral("dm_*") }, QDir::Files))
            QFile::remove(dir.absoluteFilePath(n));
        master_ = randomKey();
    }

    void signsAndVerifies() {
        Ik ik;
        DeviceList l;
        l.version = 3;
        l.ids = { dev('b'), dev('a') };
        QVERIFY(l.sign(ik.priv, server_, kUser));
        QCOMPARE(l.ids, QStringList({ dev('a'), dev('b') }));   // sorted before signing
        QCOMPARE(l.signature.size(), 64);
        QVERIFY(l.verify(ik.pub, server_, kUser));
    }

    void tamperingIsDetected() {
        Ik ik, other;
        const DeviceList l = signedList(ik, server_, 2, { dev('a'), dev('b') });

        DeviceList t = l;
        t.version = 3;
        QVERIFY(!t.verify(ik.pub, server_, kUser));

        t = l;
        t.ids = { dev('a'), dev('c') };
        QVERIFY(!t.verify(ik.pub, server_, kUser));

        t = l;
        t.ids = { dev('a') };
        QVERIFY(!t.verify(ik.pub, server_, kUser));

        t = l;
        t.signature[5] = static_cast<char>(t.signature[5] ^ 1);
        QVERIFY(!t.verify(ik.pub, server_, kUser));

        // Another key, another account, another server.
        QVERIFY(!l.verify(other.pub, server_, kUser));
        QVERIFY(!l.verify(ik.pub, server_, QStringLiteral("4243")));
        QVERIFY(!l.verify(ik.pub, QByteArray(32, 't'), kUser));
    }

    void malformedListsAreRefused() {
        Ik ik;
        DeviceList l;
        l.version = 1;
        l.ids = { dev('a'), dev('a') };
        QVERIFY(!l.sign(ik.priv, server_, kUser));   // duplicate

        l.ids = { QStringLiteral("ABCDEF") };
        QVERIFY(!l.sign(ik.priv, server_, kUser));

        l.ids = { dev('a'), dev('b'), dev('c'), dev('d'), dev('e'), dev('f') };
        QVERIFY(!l.sign(ik.priv, server_, kUser));   // six

        l.ids = {};
        QVERIFY(!l.sign(ik.priv, server_, kUser));

        l.ids = { dev('a') };
        l.version = 0;
        QVERIFY(!l.sign(ik.priv, server_, kUser));

        l.version = 1;
        QVERIFY(!l.sign(ik.priv, server_, QStringLiteral("007")));
        QVERIFY(l.sign(ik.priv, server_, kUser));
    }

    void jsonIsReadStrictly() {
        Ik ik;
        const DeviceList l = signedList(ik, server_, 7, { dev('1'), dev('2') });
        const std::optional<DeviceList> back = DeviceList::fromJson(l.toJson());
        QVERIFY(back);
        QCOMPARE(back->version, 7u);
        QCOMPARE(back->ids, l.ids);
        QCOMPARE(back->signature, l.signature);

        QJsonObject bad = l.toJson();
        bad["devices"] = QJsonArray({ dev('2'), dev('1') });          // out of order
        QVERIFY(!DeviceList::fromJson(bad));

        bad = l.toJson();
        bad["devices"] = QJsonArray({ dev('a').toUpper(), dev('b') });  // upper case
        QVERIFY(!DeviceList::fromJson(bad));

        bad = l.toJson();
        bad["version"] = 1.5;
        QVERIFY(!DeviceList::fromJson(bad));

        bad = l.toJson();
        bad["version"] = QStringLiteral("7");
        QVERIFY(!DeviceList::fromJson(bad));

        bad = l.toJson();
        bad["signature"] = QStringLiteral("!!");
        QVERIFY(!DeviceList::fromJson(bad));

        bad = l.toJson();
        bad["signature"] = QString::fromLatin1(QByteArray(63, 'x').toBase64());
        QVERIFY(!DeviceList::fromJson(bad));

        bad = l.toJson();
        bad["devices"] = QJsonArray({ dev('1'), 5 });
        QVERIFY(!DeviceList::fromJson(bad));
    }

    void theCacheOnlyGoesForward() {
        Ik ik;
        QVERIFY(!DeviceList::cached(kAccount, kPeer, master_));

        const DeviceList v2 = signedList(ik, server_, 2, { dev('a'), dev('b') }, kPeer);
        DeviceList::Update u = DeviceList::remember(kAccount, kPeer, master_, v2);
        QCOMPARE(u.status, Status::First);
        QCOMPARE(u.added, v2.ids);
        QVERIFY(u.removed.isEmpty());

        const std::optional<DeviceList> held = DeviceList::cached(kAccount, kPeer, master_);
        QVERIFY(held);
        QCOMPARE(held->version, 2u);
        QCOMPARE(held->ids, v2.ids);
        QVERIFY(held->verify(ik.pub, server_, kPeer));

        QCOMPARE(DeviceList::remember(kAccount, kPeer, master_, v2).status, Status::Same);

        const DeviceList v3 = signedList(ik, server_, 3, { dev('b'), dev('c') }, kPeer);
        u = DeviceList::remember(kAccount, kPeer, master_, v3);
        QCOMPARE(u.status, Status::Newer);
        QCOMPARE(u.added, QStringList({ dev('c') }));
        QCOMPARE(u.removed, QStringList({ dev('a') }));
        QVERIFY(u.accepted());

        // An older one is never taken back, nor another set under the same version.
        u = DeviceList::remember(kAccount, kPeer, master_, v2);
        QCOMPARE(u.status, Status::Stale);
        QVERIFY(!u.accepted());

        const DeviceList fork = signedList(ik, server_, 3, { dev('a'), dev('b'), dev('c') }, kPeer);
        QCOMPARE(DeviceList::remember(kAccount, kPeer, master_, fork).status, Status::Conflict);
        QCOMPARE(DeviceList::cached(kAccount, kPeer, master_)->ids, v3.ids);

        DeviceList broken = v3;
        broken.signature.clear();
        QCOMPARE(DeviceList::remember(kAccount, kPeer, master_, broken).status, Status::Invalid);
    }

    void selfIsKeptWithoutAPin() {
        Ik ik;
        const DeviceList mine = signedList(ik, server_, 1, { dev('a') });
        QCOMPARE(DeviceList::remember(kAccount, kUser, master_, mine).status, Status::First);
        QVERIFY(DeviceList::cached(kAccount, kUser, master_));
        QVERIFY(!DmPeerIdentityStore::load(kAccount, kUser, master_).isValid());   // not a pinned peer

        DeviceList::forget(kAccount, kUser, master_);
        QVERIFY(!DeviceList::cached(kAccount, kUser, master_));
    }

    void aLinkedServersPersonIsKeptUnderTheirStoreKey() {
        // Someone on a linked server (17g-2): signed for their userId there, kept under r<tag>-<userId> here.
        Ik ik;
        const QString remote = QStringLiteral("r") + QString(32, QLatin1Char('a')) + QStringLiteral("-") + kPeer;
        const DeviceList theirs = signedList(ik, server_, 2, { dev('a') }, kPeer);
        QVERIFY(theirs.verify(ik.pub, server_, kPeer));
        QCOMPARE(DeviceList::remember(kAccount, remote, master_, theirs).status, Status::First);
        QCOMPARE(DeviceList::cached(kAccount, remote, master_)->ids, theirs.ids);
        QVERIFY(!DeviceList::cached(kAccount, kPeer, master_));   // Not the local person of that userId.
        QCOMPARE(DeviceList::remember(kAccount, remote, master_, signedList(ik, server_, 1, { dev('b') }, kPeer)).status,
                 Status::Stale);

        // Anything that is no store key is still refused.
        for (const QString& bad : { QStringLiteral("r-7007"), QStringLiteral("rABC-7007"), QStringLiteral("0"), QString() })
            QCOMPARE(DeviceList::remember(kAccount, bad, master_, theirs).status, Status::Invalid);
    }

    void theListGoesWithThePinnedKeys() {
        Ik ik;
        const QByteArray dh(32, 'd'), sign(32, 'g');
        DmPeerIdentityStore::pin(kAccount, kPeer, master_, dh, sign, QStringLiteral("peer"));
        QCOMPARE(DeviceList::remember(kAccount, kPeer, master_, signedList(ik, server_, 4, { dev('a') }, kPeer)).status,
                 Status::First);

        // A name note, or the same keys pinned again, keeps it.
        DmPeerIdentityStore::noteName(kAccount, kPeer, master_, QStringLiteral("renamed"));
        DmPeerIdentityStore::pin(kAccount, kPeer, master_, dh, sign);
        QVERIFY(DeviceList::cached(kAccount, kPeer, master_));
        QVERIFY(DmPeerIdentityStore::load(kAccount, kPeer, master_).isValid());

        // New keys drop it: a list signed by the old key says nothing about the new one.
        DmPeerIdentityStore::pin(kAccount, kPeer, master_, QByteArray(32, 'D'), sign);
        QVERIFY(!DeviceList::cached(kAccount, kPeer, master_));
    }

    void aFullListMakesRoomWithTheDeviceSeenLongestAgo() {
        // 17d-3 (E1): not full, nothing goes.
        const QString self = dev('f');
        const QStringList four{ dev('a'), dev('b'), dev('c'), dev('d') };
        QVERIFY(!DeviceList::roomFor(four, {}, 5, self).needed);

        // Full: the one seen longest ago; one never seen counts as the oldest; of equals, the lower id.
        const QStringList five{ dev('a'), dev('b'), dev('c'), dev('d'), dev('e') };
        QHash<QString, qint64> seen{ { dev('a'), 500 }, { dev('b'), 200 }, { dev('c'), 900 }, { dev('d'), 300 }, { dev('e'), 400 } };
        DeviceList::Room room = DeviceList::roomFor(five, seen, 5, self);
        QVERIFY(room.needed && room.possible);
        QCOMPARE(room.removed, dev('b'));

        seen.remove(dev('e'));
        QCOMPARE(DeviceList::roomFor(five, seen, 5, self).removed, dev('e'));
        seen.insert(dev('e'), 200);
        QCOMPARE(DeviceList::roomFor(five, seen, 5, self).removed, dev('b'));

        // The device joining is never the one that goes; past the most allowed, none can.
        QCOMPARE(DeviceList::roomFor(five, { { dev('b'), 900 } }, 5, dev('a')).removed, dev('c'));
        room = DeviceList::roomFor(five, seen, 4, self);
        QVERIFY(room.needed && !room.possible);
        QVERIFY(DeviceList::roomFor({ self }, {}, 1, self).needed);
        QVERIFY(!DeviceList::roomFor({ self }, {}, 1, self).possible);
    }

    void aRecoveryChecksTheListBeforeWriting() {
        // 17d-3 (K5): signed by the recovered identity and no older than its keys; else nothing is written.
        Ik ik, other;
        const DeviceList l = signedList(ik, server_, 4, { dev('a'), dev('b') });
        QVERIFY(l.admitsRecovery(ik.pub, server_, kUser, 4));
        QVERIFY(l.admitsRecovery(ik.pub, server_, kUser, 3));
        QVERIFY(!l.admitsRecovery(ik.pub, server_, kUser, 5));
        QVERIFY(!l.admitsRecovery(other.pub, server_, kUser, 1));
        QVERIFY(!l.admitsRecovery(ik.pub, QByteArray(32, 't'), kUser, 1));
        QVERIFY(!l.admitsRecovery(ik.pub, server_, kPeer, 1));
    }
};

QTEST_MAIN(TestDeviceList)
#include "tst_devicelist.moc"
