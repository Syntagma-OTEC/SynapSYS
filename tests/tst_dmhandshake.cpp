/**
 * @file tst_dmhandshake.cpp
 * @brief X3DH bundle verification (protocol 54: per device) and session-key agreement.
 *
 * Two distinct properties are under test. First, that both halves of the
 * handshake derive the *same* key - if they ever diverge, DMs silently stop
 * decrypting - and only between the two devices named. Second, that
 * verifyBundle() actually rejects bad signatures: the server's over the
 * bundle, the identity key's over the device list and over each device's
 * signed prekey. Those checks are what stand between a user and a server
 * operator who substitutes a key or adds a device, so a test that only
 * covers the happy path would be worse than none.
 */

#include <QtTest>
#include <sodium.h>
#include "src/network/DeviceList.h"
#include "src/network/DmHandshakeService.h"
#include "src/network/PrekeyService.h"
#include "src/network/SecureProtocol.h"

using synapsys::network::DeviceList;
using synapsys::network::DmDeviceBundle;
using synapsys::network::DmHandshakeService;
using synapsys::network::PrekeyService;

namespace {

struct BoxPair { QByteArray pub, priv; };
struct SignPair { QByteArray pub, priv; };

BoxPair boxPair() {
    BoxPair p;
    p.pub.resize(crypto_box_PUBLICKEYBYTES);
    p.priv.resize(crypto_box_SECRETKEYBYTES);
    crypto_box_keypair(reinterpret_cast<unsigned char*>(p.pub.data()),
                       reinterpret_cast<unsigned char*>(p.priv.data()));
    return p;
}

SignPair signPair() {
    SignPair p;
    p.pub.resize(crypto_sign_PUBLICKEYBYTES);
    p.priv.resize(crypto_sign_SECRETKEYBYTES);
    crypto_sign_keypair(reinterpret_cast<unsigned char*>(p.pub.data()),
                        reinterpret_cast<unsigned char*>(p.priv.data()));
    return p;
}

QByteArray sign(const QByteArray& msg, const QByteArray& signPriv) {
    QByteArray sig(crypto_sign_BYTES, 0);
    crypto_sign_detached(reinterpret_cast<unsigned char*>(sig.data()), nullptr,
                         reinterpret_cast<const unsigned char*>(msg.constData()), msg.size(),
                         reinterpret_cast<const unsigned char*>(signPriv.constData()));
    return sig;
}

const QString kDevA = QString(32, QLatin1Char('a'));
const QString kDevB = QString(32, QLatin1Char('b'));
const QString kDevC = QString(32, QLatin1Char('c'));
const QString kAliceDev = QString(32, QLatin1Char('1'));

/** A complete, internally consistent bundle of two devices plus the server that signed it. */
struct Fixture {
    QByteArray userId = QByteArray("4242");
    qint64 timestampMs = 1758000000000LL;

    BoxPair  identityDh, spkA, opkA, spkB;
    SignPair identitySign, serverIdentity;
    DeviceList list;
    QList<DmDeviceBundle> devices;
    QByteArray serverSignature;

    Fixture() {
        identityDh     = boxPair();
        spkA           = boxPair();
        opkA           = boxPair();
        spkB           = boxPair();
        identitySign   = signPair();
        serverIdentity = signPair();

        list.version = 3;
        list.ids = { kDevA, kDevB };
        if (!list.sign(identitySign.priv, serverIdentity.pub, QString::fromLatin1(userId))) qFatal("list");

        DmDeviceBundle a;
        a.deviceId = kDevA.toLatin1();
        a.spkPublicKey = spkA.pub;
        a.spkKeyId = 11;
        a.spkSignature = sign(spkMessage(a), identitySign.priv);
        a.opkPublicKey = opkA.pub;
        a.opkKeyId = 22;

        DmDeviceBundle b;
        b.deviceId = kDevB.toLatin1();
        b.spkPublicKey = spkB.pub;
        b.spkKeyId = 33;
        b.spkSignature = sign(spkMessage(b), identitySign.priv);

        devices = { a, b };
        resign();
    }

    // What the identity key signs for a device's signed prekey: this account, on this server, this device.
    QByteArray spkMessage(const DmDeviceBundle& d) const {
        return synapsys::network::signedPrekeyMessage(serverIdentity.pub, userId, d.deviceId, d.spkKeyId, d.spkPublicKey);
    }

    // What the server signs, as the server builds it.
    QByteArray signedPayload() const {
        return synapsys::network::dmBundleTranscript(userId, identityDh.pub, identitySign.pub, list.version,
                                                     list.signature, devices, timestampMs);
    }

    void resign() { serverSignature = sign(signedPayload(), serverIdentity.priv); }

    DmHandshakeService::VerifiedBundle verify() const {
        return DmHandshakeService::verifyBundle(serverIdentity.pub, userId, identityDh.pub, identitySign.pub,
                                                list, devices, timestampMs, serverSignature);
    }
};

} // namespace

class TestDmHandshake : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QCOMPARE(sodium_init() >= 0, true); }

    void bothSidesDeriveSameKey_withOpk();
    void bothSidesDeriveSameKey_withoutOpk();
    void opkChangesTheDerivedKey();
    void ephemeralKeyIsFreshEachHandshake();
    void aModeChangedInTransitLeavesTheSidesWithDifferentKeys();
    void theKeyIsBoundToBothDevices();
    void malformedDeviceIdsAreRefused();

    void verifyBundle_acceptsConsistentBundle();
    void verifyBundle_acceptsADeviceWithoutPrekeysLeftOut();
    void verifyBundle_rejectsForgedSpkSignature();
    void verifyBundle_rejectsSpkSignedByWrongIdentity();
    void verifyBundle_rejectsSpkOfAnotherDevice();
    void verifyBundle_rejectsForgedServerSignature();
    void verifyBundle_rejectsServerSignatureFromAnotherServer();
    void verifyBundle_rejectsAlteredUserId();
    void verifyBundle_rejectsAlteredTimestamp();
    void verifyBundle_rejectsADeviceTheServerAdded();
    void verifyBundle_rejectsAListSignedByAnotherKey();
    void verifyBundle_rejectsADeviceOffTheList();
    void verifyBundle_rejectsUnsortedOrRepeatedDevices();
    void verifyBundle_rejectsSpkSignedBeforeDevices();
    void verifyBundle_rejectsSpkUnderAnotherKeyId();
    void verifyBundle_rejectsKeysOfTheWrongLength();
    void generatedSignedPrekeyPassesVerification();
    void signatureMatchesOnlyItsServerAccountAndDevice();
    void generateSignedPrekeyRefusesAMissingAccountOrDevice();
};

void TestDmHandshake::bothSidesDeriveSameKey_withOpk() {
    const BoxPair alice = boxPair();
    Fixture bob;

    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, true, bob.opkA.pub, false, kAliceDev, kDevA);

    const QByteArray responderKey = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv, alice.pub, initiated.ephemeralPublicKey, false,
        kAliceDev, kDevA);

    QCOMPARE(initiated.sessionKey.size(), 32);
    QCOMPARE(responderKey, initiated.sessionKey);
}

void TestDmHandshake::bothSidesDeriveSameKey_withoutOpk() {
    const BoxPair alice = boxPair();
    Fixture bob;

    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkB.pub, false, QByteArray(), false, kAliceDev, kDevB);

    const QByteArray responderKey = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spkB.priv, QByteArray(), alice.pub, initiated.ephemeralPublicKey, false,
        kAliceDev, kDevB);

    QCOMPARE(responderKey, initiated.sessionKey);
}

void TestDmHandshake::opkChangesTheDerivedKey() {
    const BoxPair alice = boxPair();
    Fixture bob;

    // Same inputs, only the OPK participates or not - the fourth DH must
    // actually feed the KDF, otherwise the one-time prekey is decorative.
    auto withOpk = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, true, bob.opkA.pub, false, kAliceDev, kDevA);
    auto withoutOpk = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, false, QByteArray(), false, kAliceDev, kDevA);

    QVERIFY(withOpk.sessionKey != withoutOpk.sessionKey);
}

void TestDmHandshake::ephemeralKeyIsFreshEachHandshake() {
    const BoxPair alice = boxPair();
    Fixture bob;

    QSet<QByteArray> eks, keys;
    for (int i = 0; i < 25; ++i) {
        auto r = DmHandshakeService::initiateHandshake(
            alice.priv, bob.identityDh.pub, bob.spkA.pub, true, bob.opkA.pub, false, kAliceDev, kDevA);
        eks.insert(r.ephemeralPublicKey);
        keys.insert(r.sessionKey);
    }

    QCOMPARE(eks.size(), 25);
    QCOMPARE(keys.size(), 25);
}

void TestDmHandshake::aModeChangedInTransitLeavesTheSidesWithDifferentKeys() {
    const BoxPair alice = boxPair();
    Fixture bob;

    // Asked for with history off; the request as relayed says on.
    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, true, bob.opkA.pub, true, kAliceDev, kDevA);
    const QByteArray told = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv, alice.pub, initiated.ephemeralPublicKey, false,
        kAliceDev, kDevA);
    QVERIFY(told != initiated.sessionKey);

    // Told as it was asked: the same key.
    const QByteArray honest = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv, alice.pub, initiated.ephemeralPublicKey, true,
        kAliceDev, kDevA);
    QCOMPARE(honest, initiated.sessionKey);

    // Nor does the key come out the same under another identity claimed for the initiator.
    const BoxPair mallory = boxPair();
    QVERIFY(DmHandshakeService::completeAsResponder(bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv,
                                                    mallory.pub, initiated.ephemeralPublicKey, true, kAliceDev, kDevA)
            != initiated.sessionKey);
}

void TestDmHandshake::theKeyIsBoundToBothDevices() {
    const BoxPair alice = boxPair();
    Fixture bob;

    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, true, bob.opkA.pub, false, kAliceDev, kDevA);

    // A relay that names another requesting device, or delivers to another device.
    QVERIFY(DmHandshakeService::completeAsResponder(bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv, alice.pub,
                                                    initiated.ephemeralPublicKey, false, kDevC, kDevA)
            != initiated.sessionKey);
    QVERIFY(DmHandshakeService::completeAsResponder(bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv, alice.pub,
                                                    initiated.ephemeralPublicKey, false, kAliceDev, kDevB)
            != initiated.sessionKey);

    // Initiator and responder devices are not interchangeable.
    QVERIFY(DmHandshakeService::completeAsResponder(bob.identityDh.priv, bob.spkA.priv, bob.opkA.priv, alice.pub,
                                                    initiated.ephemeralPublicKey, false, kDevA, kAliceDev)
            != initiated.sessionKey);
}

void TestDmHandshake::malformedDeviceIdsAreRefused() {
    const BoxPair alice = boxPair();
    Fixture bob;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, false, QByteArray(), false, QString(), kDevA));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spkA.pub, false, QByteArray(), false, kAliceDev, kDevA.toUpper()));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spkA.priv, QByteArray(), alice.pub, alice.pub, false, kAliceDev, QStringLiteral("x")));
}

void TestDmHandshake::verifyBundle_acceptsConsistentBundle() {
    Fixture f;
    const DmHandshakeService::VerifiedBundle v = f.verify();   // must not throw
    QCOMPARE(v.list.version, 3u);
    QCOMPARE(v.list.ids, QStringList({ kDevA, kDevB }));
    QCOMPARE(v.devices.size(), 2);
    QVERIFY(v.find(kDevA) && v.find(kDevA)->opkPublicKey == f.opkA.pub);
    QVERIFY(v.find(kDevB) && v.find(kDevB)->opkPublicKey.isEmpty());
    QVERIFY(!v.find(kDevC));
}

// Listed but without a signed prekey yet: not reachable, and fine.
void TestDmHandshake::verifyBundle_acceptsADeviceWithoutPrekeysLeftOut() {
    Fixture f;
    f.devices.removeLast();
    f.resign();
    const DmHandshakeService::VerifiedBundle v = f.verify();
    QCOMPARE(v.list.ids.size(), 2);
    QCOMPARE(v.devices.size(), 1);
    QVERIFY(!v.find(kDevB));
}

void TestDmHandshake::verifyBundle_rejectsForgedSpkSignature() {
    Fixture f;
    f.devices[1].spkSignature[0] = static_cast<char>(f.devices[1].spkSignature[0] ^ 0x01);
    f.resign();   // the server still vouches
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsSpkSignedByWrongIdentity() {
    Fixture f;
    const SignPair attacker = signPair();
    f.devices[0].spkSignature = sign(f.spkMessage(f.devices[0]), attacker.priv);
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

// One device's genuine signed prekey handed out as another device's.
void TestDmHandshake::verifyBundle_rejectsSpkOfAnotherDevice() {
    Fixture f;
    f.devices[1].spkPublicKey = f.devices[0].spkPublicKey;
    f.devices[1].spkKeyId = f.devices[0].spkKeyId;
    f.devices[1].spkSignature = f.devices[0].spkSignature;
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsForgedServerSignature() {
    Fixture f;
    f.serverSignature[0] = static_cast<char>(f.serverSignature[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsServerSignatureFromAnotherServer() {
    // The pinned TOFU key is what makes this meaningful: a bundle signed by
    // some other server must not be accepted for this one.
    Fixture f;
    const SignPair otherServer = signPair();
    f.serverSignature = sign(f.signedPayload(), otherServer.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsAlteredUserId() {
    Fixture f;
    const QByteArray signedFor = f.serverSignature;
    f.userId = QByteArray("9999");
    f.serverSignature = signedFor;
    try {
        f.verify();
        QFAIL("a bundle the server signed for another id was accepted");
    } catch (const std::runtime_error& e) {
        QVERIFY2(QByteArray(e.what()).startsWith("Server signature"), e.what());
    }

    // And with the server's word for 9999, the list and prekeys are still 4242's.
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsAlteredTimestamp() {
    Fixture f;
    f.timestampMs += 1;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

// The server can sign anything of its own, but not the account's list.
void TestDmHandshake::verifyBundle_rejectsADeviceTheServerAdded() {
    Fixture f;
    const SignPair serverHeld = signPair();
    f.list.ids = { kDevA, kDevB, kDevC };
    f.list.version = 4;

    DmDeviceBundle c;
    c.deviceId = kDevC.toLatin1();
    c.spkPublicKey = boxPair().pub;
    c.spkKeyId = 44;
    c.spkSignature = sign(f.spkMessage(c), f.identitySign.priv);   // even a prekey that verifies
    f.devices << c;
    f.resign();
    try {
        f.verify();
        QFAIL("a device list the account did not sign was accepted");
    } catch (const std::runtime_error& e) {
        QVERIFY2(QByteArray(e.what()).startsWith("Device list"), e.what());
    }
    Q_UNUSED(serverHeld);
}

void TestDmHandshake::verifyBundle_rejectsAListSignedByAnotherKey() {
    Fixture f;
    const SignPair attacker = signPair();
    QVERIFY(f.list.sign(attacker.priv, f.serverIdentity.pub, QString::fromLatin1(f.userId)));
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsADeviceOffTheList() {
    Fixture f;
    f.devices[1].deviceId = kDevC.toLatin1();
    f.devices[1].spkSignature = sign(f.spkMessage(f.devices[1]), f.identitySign.priv);
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsUnsortedOrRepeatedDevices() {
    Fixture f;
    f.devices.swapItemsAt(0, 1);
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());

    Fixture g;
    g.devices[1] = g.devices[0];
    g.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, g.verify());

    Fixture h;
    h.list.ids = { kDevA };
    QVERIFY(h.list.sign(h.identitySign.priv, h.serverIdentity.pub, QString::fromLatin1(h.userId)));
    h.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, h.verify());   // more parts than devices
}

// Before protocol 54 the signed prekey was not bound to a device.
void TestDmHandshake::verifyBundle_rejectsSpkSignedBeforeDevices() {
    Fixture f;
    QByteArray v1 = QByteArrayLiteral("SynapSYS-dm-signed-prekey-v1");
    synapsys::network::appendFramed(v1, f.serverIdentity.pub);
    synapsys::network::appendFramed(v1, f.userId);
    synapsys::network::appendFramed(v1, QByteArray::number(f.devices[0].spkKeyId));
    synapsys::network::appendFramed(v1, f.devices[0].spkPublicKey);
    f.devices[0].spkSignature = sign(v1, f.identitySign.priv);
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsSpkUnderAnotherKeyId() {
    Fixture f;
    f.devices[0].spkKeyId += 1;
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsKeysOfTheWrongLength() {
    Fixture f;
    f.devices[0].opkPublicKey.chop(1);
    f.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());

    Fixture g;
    g.identityDh.pub.chop(1);
    g.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, g.verify());
}

// What a device makes, end to end: generated, then checked as a peer checks it.
void TestDmHandshake::generatedSignedPrekeyPassesVerification() {
    Fixture f;
    const PrekeyService::SignedPrekey spk =
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, f.userId, kDevB.toLatin1());
    f.devices[1].spkPublicKey = spk.publicKey;
    f.devices[1].spkKeyId = spk.keyId;
    f.devices[1].spkSignature = spk.signature;
    f.resign();
    f.verify();   // must not throw

    // The same prekey published for the other device does not pass.
    Fixture g = f;
    g.devices[0].spkPublicKey = spk.publicKey;
    g.devices[0].spkKeyId = spk.keyId;
    g.devices[0].spkSignature = spk.signature;
    g.resign();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, g.verify());
}

// What decides at sign-in that a stored prekey is replaced.
void TestDmHandshake::signatureMatchesOnlyItsServerAccountAndDevice() {
    Fixture f;
    const QByteArray dev = kDevA.toLatin1();
    const PrekeyService::SignedPrekey spk =
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, f.userId, dev);
    QVERIFY(PrekeyService::signatureMatches(spk, f.identitySign.pub, f.serverIdentity.pub, f.userId, dev));
    QVERIFY(!PrekeyService::signatureMatches(spk, f.identitySign.pub, signPair().pub, f.userId, dev));
    QVERIFY(!PrekeyService::signatureMatches(spk, f.identitySign.pub, f.serverIdentity.pub, QByteArray("5151"), dev));
    QVERIFY(!PrekeyService::signatureMatches(spk, signPair().pub, f.serverIdentity.pub, f.userId, dev));
    QVERIFY(!PrekeyService::signatureMatches(spk, f.identitySign.pub, f.serverIdentity.pub, f.userId, kDevB.toLatin1()));
    QVERIFY(!PrekeyService::signatureMatches(spk, f.identitySign.pub, f.serverIdentity.pub, f.userId, QByteArray()));

    // One signed as before protocol 54: no device in it.
    PrekeyService::SignedPrekey old = spk;
    QByteArray v1 = QByteArrayLiteral("SynapSYS-dm-signed-prekey-v1");
    synapsys::network::appendFramed(v1, f.serverIdentity.pub);
    synapsys::network::appendFramed(v1, f.userId);
    synapsys::network::appendFramed(v1, QByteArray::number(old.keyId));
    synapsys::network::appendFramed(v1, old.publicKey);
    old.signature = sign(v1, f.identitySign.priv);
    QVERIFY(!PrekeyService::signatureMatches(old, f.identitySign.pub, f.serverIdentity.pub, f.userId, dev));
}

void TestDmHandshake::generateSignedPrekeyRefusesAMissingAccountOrDevice() {
    Fixture f;
    const QByteArray dev = kDevA.toLatin1();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, QByteArray("0"), dev));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        PrekeyService::generateSignedPrekey(f.identitySign.priv, QByteArray(), f.userId, dev));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, f.userId, QByteArray()));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, f.userId, kDevA.toUpper().toLatin1()));
}

QTEST_APPLESS_MAIN(TestDmHandshake)
#include "tst_dmhandshake.moc"
