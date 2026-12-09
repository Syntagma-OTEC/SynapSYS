/**
 * @file tst_dmpeeridentity.cpp
 * @brief Pinning other users' DM identity keys, and the safety number.
 *
 * The property that matters most here is symmetry: both people must compute
 * the same safety number from opposite viewpoints, or comparing them out of
 * band proves nothing. It is also the one that would fail silently - each side
 * would see a stable, plausible-looking number that simply never matched.
 */

#include <QtTest>
#include <QStandardPaths>
#include <QDir>
#include <QFile>
#include <sodium.h>

#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/vault/AccountFiles.h"
#include "src/vault/LocalVault.h"
#include "src/vault/SealedFiles.h"
#include <QJsonDocument>
#include <QJsonObject>

using synapsys::crypto::DmAddress;
using synapsys::network::DmPeerIdentityStore;
using synapsys::network::AccountFiles;
using synapsys::network::LocalVault;
using Trust = DmPeerIdentityStore::Trust;

namespace {
    const QString kAccount = QStringLiteral("A1B2C3D4E5F60718293A4B5C6D7E8F90");
    const QString kPeer    = QStringLiteral("7007");
    const QString kSecret  = QStringLiteral("secret-a");

    QByteArray key(char fill, int len = 32) { return QByteArray(len, fill); }
}

class TestDmPeerIdentity : public QObject {
    Q_OBJECT
private slots:
    void initTestCase();
    void init();

    void firstContactPinsAndThenMatches();
    void aDifferentKeyIsReportedAsChanged();
    void eitherHalfChangingIsEnough();
    void checkDoesNotWriteOnItsOwn();
    void acceptingAChangeClearsVerified();
    void firstSeenSurvivesAReKey();
    void aKnownNameUnderAnotherAccountIsNoticed();

    void safetyNumberIsSymmetric();
    void safetyNumberChangesWithEitherKey();
    void safetyNumberChangesWithEitherParty();

    void purgeRemovesThePeerStore();
    void aDamagedPeersFileIsSetAsideNotFatal();
    void verifiedPeersComeFromOneRead();

private:
    QByteArray master_;
};

void TestDmPeerIdentity::initTestCase() {
    QCOMPARE(sodium_init() >= 0, true);
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName(QStringLiteral("Syntagma"));
    QCoreApplication::setApplicationName(QStringLiteral("tst_dmpeeridentity"));
    QVERIFY(AccountFiles::dataDir().contains(QStringLiteral("qttest")));
}

void TestDmPeerIdentity::init() {
    QDir dir(AccountFiles::dataDir());
    if (dir.exists())
        for (const QString& n : dir.entryList({QStringLiteral("dm_*")}, QDir::Files))
            QFile::remove(dir.absoluteFilePath(n));

    master_ = LocalVault::unlock(kAccount, kSecret, QStringLiteral("0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a")).masterKey;
}

void TestDmPeerIdentity::firstContactPinsAndThenMatches() {
    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, master_, key('a'), key('b')),
             Trust::FirstContact);

    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));

    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, master_, key('a'), key('b')),
             Trust::Match);

    const auto held = DmPeerIdentityStore::load(kAccount, kPeer, master_);
    QVERIFY(held.isValid());
    QCOMPARE(held.dhPublicKey, key('a'));
    QCOMPARE(held.verified, false);      // pinned is not verified
    QVERIFY(held.firstSeenMs > 0);
}

void TestDmPeerIdentity::aDifferentKeyIsReportedAsChanged() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));
    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, master_, key('z'), key('b')),
             Trust::Changed);
}

void TestDmPeerIdentity::eitherHalfChangingIsEnough() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));

    // Swapping only the DH key is enough to read messages; swapping only the
    // signing key is enough to forge prekeys. Both must count.
    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, master_, key('z'), key('b')), Trust::Changed);
    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, master_, key('a'), key('z')), Trust::Changed);
}

void TestDmPeerIdentity::checkDoesNotWriteOnItsOwn() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));

    // A check that silently re-pinned would make the whole store pointless:
    // the second look would always agree with the first.
    DmPeerIdentityStore::check(kAccount, kPeer, master_, key('z'), key('z'));
    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, master_, key('z'), key('z')),
             Trust::Changed);
    QCOMPARE(DmPeerIdentityStore::load(kAccount, kPeer, master_).dhPublicKey, key('a'));
}

void TestDmPeerIdentity::acceptingAChangeClearsVerified() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));
    DmPeerIdentityStore::setVerified(kAccount, kPeer, master_, true);
    QCOMPARE(DmPeerIdentityStore::load(kAccount, kPeer, master_).verified, true);

    // Whatever was confirmed out of band was confirmed about the old key.
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('z'), key('y'));
    QCOMPARE(DmPeerIdentityStore::load(kAccount, kPeer, master_).verified, false);
}

void TestDmPeerIdentity::aKnownNameUnderAnotherAccountIsNoticed() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'), QStringLiteral("Alice"));

    // Another account going by the same name, however it is spelt.
    QVERIFY(DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("alice")));
    // Not the same account under its own name, nor a name nobody had.
    QVERIFY(!DmPeerIdentityStore::nameTakenByAnother(kAccount, kPeer, master_, QStringLiteral("Alice")));
    QVERIFY(!DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("Bob")));
    QVERIFY(!DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QString()));

    // Nor by a name that only looks like it: a digit, another script, a stroke for an l.
    QVERIFY(DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("a1ice")));
    QVERIFY(DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("аlice")));
    QVERIFY(DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("a|ice")));
    QVERIFY(DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("ᴀlice")));

    // Renamed since: the old name is free, the new one is theirs.
    DmPeerIdentityStore::noteName(kAccount, kPeer, master_, QStringLiteral("Alicia"));
    QVERIFY(!DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("Alice")));
    QVERIFY(DmPeerIdentityStore::nameTakenByAnother(kAccount, QStringLiteral("8008"), master_, QStringLiteral("Alicia")));
}

void TestDmPeerIdentity::firstSeenSurvivesAReKey() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));
    const qint64 first = DmPeerIdentityStore::load(kAccount, kPeer, master_).firstSeenMs;
    QVERIFY(first > 0);

    QTest::qWait(5);
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('z'), key('y'));
    QCOMPARE(DmPeerIdentityStore::load(kAccount, kPeer, master_).firstSeenMs, first);
}

void TestDmPeerIdentity::safetyNumberIsSymmetric() {
    const QByteArray aDh = key('a'), aSign = key('b');
    const QByteArray bDh = key('c'), bSign = key('d');
    const DmAddress alice { key('s'), QStringLiteral("100") }, bob { key('s'), QStringLiteral("200") };

    // Alice passes her keys first; Bob passes his. Same number or the whole
    // exercise of reading it to each other is theatre.
    QCOMPARE(DmPeerIdentityStore::safetyNumber(alice, aDh, aSign, bob, bDh, bSign),
             DmPeerIdentityStore::safetyNumber(bob, bDh, bSign, alice, aDh, aSign));
}

void TestDmPeerIdentity::safetyNumberChangesWithEitherKey() {
    const DmAddress a { key('s'), QStringLiteral("100") }, b { key('s'), QStringLiteral("200") };
    const QString base = DmPeerIdentityStore::safetyNumber(a, key('a'), key('b'), b, key('c'), key('d'));

    QVERIFY(DmPeerIdentityStore::safetyNumber(a, key('z'), key('b'), b, key('c'), key('d')) != base);
    QVERIFY(DmPeerIdentityStore::safetyNumber(a, key('a'), key('z'), b, key('c'), key('d')) != base);
    QVERIFY(DmPeerIdentityStore::safetyNumber(a, key('a'), key('b'), b, key('z'), key('d')) != base);
    QVERIFY(DmPeerIdentityStore::safetyNumber(a, key('a'), key('b'), b, key('c'), key('z')) != base);
}

// The same keys for someone else, or on another server, are not the same conversation.
void TestDmPeerIdentity::safetyNumberChangesWithEitherParty() {
    const DmAddress a { key('s'), QStringLiteral("100") }, b { key('s'), QStringLiteral("200") };
    const QString base = DmPeerIdentityStore::safetyNumber(a, key('a'), key('b'), b, key('c'), key('d'));

    const DmAddress otherId { key('s'), QStringLiteral("201") }, otherServer { key('t'), QStringLiteral("200") };
    QVERIFY(DmPeerIdentityStore::safetyNumber(a, key('a'), key('b'), otherId, key('c'), key('d')) != base);
    QVERIFY(DmPeerIdentityStore::safetyNumber(a, key('a'), key('b'), otherServer, key('c'), key('d')) != base);
    QVERIFY(DmPeerIdentityStore::safetyNumber(otherServer, key('a'), key('b'), b, key('c'), key('d')) != base);
}

void TestDmPeerIdentity::purgeRemovesThePeerStore() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));

    const QString path = AccountFiles::dataDir() + "/dm_peers_" + kAccount + ".json";
    QVERIFY(QFile::exists(path));

    // Sealed under the master key, so a vault reset has to take it too -
    // otherwise it survives sealed under a key nothing can reach.
    LocalVault::purge(kAccount);
    QVERIFY(!QFile::exists(path));
}

void TestDmPeerIdentity::aDamagedPeersFileIsSetAsideNotFatal() {
    DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('a'), key('b'));
    QVERIFY(!DmPeerIdentityStore::takeDamaged());

    // Opened under a key that is not the file's: what bit rot, or a hand, leaves behind.
    const QByteArray other = LocalVault::unlock(QStringLiteral("B1B2C3D4E5F60718293A4B5C6D7E8F90"), kSecret,
                                                QStringLiteral("0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a0a")).masterKey;
    QVERIFY(other != master_);

    // Nothing is thrown out of it; every peer is a first contact again, and the file is kept apart.
    QVERIFY(!DmPeerIdentityStore::load(kAccount, kPeer, other).isValid());
    QVERIFY(DmPeerIdentityStore::takeDamaged());
    QVERIFY(!DmPeerIdentityStore::takeDamaged());      // said once

    const QString path = AccountFiles::dataDir() + "/dm_peers_" + kAccount + ".json";
    QVERIFY(!QFile::exists(path));
    QCOMPARE(QDir(AccountFiles::dataDir()).entryList({ QStringLiteral("dm_peers_%1.json.unreadable-*").arg(kAccount) },
                                                   QDir::Files).size(), 1);

    // A later client's file: read as empty, left where it is, and nothing pinned over it.
    QVERIFY(QFile::rename(QDir(AccountFiles::dataDir()).absoluteFilePath(QDir(AccountFiles::dataDir()).entryList(
        { QStringLiteral("dm_peers_%1.json.unreadable-*").arg(kAccount) }, QDir::Files).first()), path));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject later = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    later[QStringLiteral("format")] = synapsys::network::SealedFiles::kSealedFormat + 1;
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(later).toJson());
    file.close();
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray before = file.readAll();
    file.close();
    QVERIFY(!DmPeerIdentityStore::load(kAccount, kPeer, master_).isValid());
    QVERIFY(!DmPeerIdentityStore::takeDamaged());
    QVERIFY_THROWS_EXCEPTION(std::exception, DmPeerIdentityStore::pin(kAccount, kPeer, master_, key('c'), key('d')));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), before);
    file.close();
    QFile::remove(path);

    // And a new one can be written and read.
    DmPeerIdentityStore::pin(kAccount, kPeer, other, key('c'), key('d'));
    QCOMPARE(DmPeerIdentityStore::check(kAccount, kPeer, other, key('c'), key('d')), Trust::Match);
}

void TestDmPeerIdentity::verifiedPeersComeFromOneRead() {
    DmPeerIdentityStore::pin(kAccount, QStringLiteral("1"), master_, key('a'), key('b'));
    DmPeerIdentityStore::pin(kAccount, QStringLiteral("2"), master_, key('c'), key('d'));
    DmPeerIdentityStore::setVerified(kAccount, QStringLiteral("2"), master_, true);

    const QSet<QString> verified = DmPeerIdentityStore::verifiedPeers(kAccount, master_);
    QCOMPARE(verified, QSet<QString>{ QStringLiteral("2") });
    QVERIFY(DmPeerIdentityStore::verifiedPeers(QStringLiteral("C1B2C3D4E5F60718293A4B5C6D7E8F90"), master_).isEmpty());
}

QTEST_APPLESS_MAIN(TestDmPeerIdentity)
#include "tst_dmpeeridentity.moc"
