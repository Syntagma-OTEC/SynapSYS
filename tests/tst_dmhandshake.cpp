/**
 * @file tst_dmhandshake.cpp
 * @brief X3DH bundle verification and session-key agreement.
 *
 * Two distinct properties are under test. First, that both halves of the
 * handshake derive the *same* key - if they ever diverge, DMs silently stop
 * decrypting. Second, that verifyBundle() actually rejects bad signatures:
 * that check is the only thing standing between a user and a server operator
 * who substitutes a DM identity key, so a test that only covers the happy
 * path would be worse than none.
 */

#include <QtTest>
#include <sodium.h>
#include "src/network/DmHandshakeService.h"
#include "src/network/PrekeyService.h"
#include "src/network/SecureProtocol.h"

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

/** A complete, internally consistent prekey bundle plus the server that signed it. */
struct Fixture {
    QByteArray userId = QByteArray("4242");
    qint64 spkKeyId = 11, opkKeyId = 22, timestampMs = 1758000000000LL;
    bool hasOpk = true;

    BoxPair  identityDh, spk, opk;
    SignPair identitySign, serverIdentity;
    QByteArray spkSignature, serverSignature;

    explicit Fixture(bool withOpk = true) {
        hasOpk         = withOpk;
        identityDh     = boxPair();
        spk            = boxPair();
        opk            = boxPair();
        identitySign   = signPair();
        serverIdentity = signPair();

        spkSignature = sign(spkMessage(), identitySign.priv);
        serverSignature = sign(signedPayload(), serverIdentity.priv);
    }

    // What the identity key signs for the signed prekey: this account, on this server.
    QByteArray spkMessage() const {
        return synapsys::network::signedPrekeyMessage(serverIdentity.pub, userId, spkKeyId, spk.pub);
    }

    // What the server signs, as the server builds it.
    QByteArray signedPayload() const {
        return synapsys::network::dmBundleTranscript(userId, identityDh.pub, identitySign.pub, spk.pub, spkSignature,
                                                     spkKeyId, hasOpk ? opk.pub : QByteArray(), opkKeyId, timestampMs);
    }

    void verify() const {
        DmHandshakeService::verifyBundle(
            serverIdentity.pub, userId, identityDh.pub, identitySign.pub,
            spk.pub, spkSignature, spkKeyId,
            hasOpk, opk.pub, opkKeyId, timestampMs, serverSignature);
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

    void verifyBundle_acceptsConsistentBundle();
    void verifyBundle_rejectsForgedSpkSignature();
    void verifyBundle_rejectsSpkSignedByWrongIdentity();
    void verifyBundle_rejectsForgedServerSignature();
    void verifyBundle_rejectsServerSignatureFromAnotherServer();
    void verifyBundle_rejectsAlteredUserId();
    void verifyBundle_rejectsAlteredTimestamp();
    void verifyBundle_rejectsUntaggedSpkSignature();
    void verifyBundle_rejectsSpkSignedForAnotherAccount();
    void verifyBundle_rejectsSpkSignedForAnotherServer();
    void verifyBundle_rejectsSpkUnderAnotherKeyId();
    void generatedSignedPrekeyPassesVerification();
    void signatureMatchesOnlyItsServerAndAccount();
    void generateSignedPrekeyRefusesAMissingAccount();
    void aModeChangedInTransitLeavesTheSidesWithDifferentKeys();
};

void TestDmHandshake::aModeChangedInTransitLeavesTheSidesWithDifferentKeys() {
    const BoxPair alice = boxPair();
    Fixture bob(true);

    // Asked for with history off; the request as relayed says on.
    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spk.pub, true, bob.opk.pub, true);
    const QByteArray told = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spk.priv, bob.opk.priv, alice.pub, initiated.ephemeralPublicKey, false);
    QVERIFY(told != initiated.sessionKey);

    // Told as it was asked: the same key.
    const QByteArray honest = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spk.priv, bob.opk.priv, alice.pub, initiated.ephemeralPublicKey, true);
    QCOMPARE(honest, initiated.sessionKey);

    // Nor does the key come out the same under another identity claimed for the initiator.
    const BoxPair mallory = boxPair();
    QVERIFY(DmHandshakeService::completeAsResponder(bob.identityDh.priv, bob.spk.priv, bob.opk.priv,
                                                    mallory.pub, initiated.ephemeralPublicKey, true)
            != initiated.sessionKey);
}

void TestDmHandshake::bothSidesDeriveSameKey_withOpk() {
    const BoxPair alice = boxPair();
    Fixture bob(true);

    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spk.pub, true, bob.opk.pub, false);

    const QByteArray responderKey = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spk.priv, bob.opk.priv,
        alice.pub, initiated.ephemeralPublicKey, false);

    QCOMPARE(initiated.sessionKey.size(), 32);
    QCOMPARE(responderKey, initiated.sessionKey);
}

void TestDmHandshake::bothSidesDeriveSameKey_withoutOpk() {
    const BoxPair alice = boxPair();
    Fixture bob(false);

    auto initiated = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spk.pub, false, QByteArray(), false);

    const QByteArray responderKey = DmHandshakeService::completeAsResponder(
        bob.identityDh.priv, bob.spk.priv, QByteArray(),
        alice.pub, initiated.ephemeralPublicKey, false);

    QCOMPARE(responderKey, initiated.sessionKey);
}

void TestDmHandshake::opkChangesTheDerivedKey() {
    const BoxPair alice = boxPair();
    Fixture bob(true);

    // Same inputs, only the OPK participates or not - the fourth DH must
    // actually feed the KDF, otherwise the one-time prekey is decorative.
    auto withOpk = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spk.pub, true, bob.opk.pub, false);
    auto withoutOpk = DmHandshakeService::initiateHandshake(
        alice.priv, bob.identityDh.pub, bob.spk.pub, false, QByteArray(), false);

    QVERIFY(withOpk.sessionKey != withoutOpk.sessionKey);
}

void TestDmHandshake::ephemeralKeyIsFreshEachHandshake() {
    const BoxPair alice = boxPair();
    Fixture bob(true);

    QSet<QByteArray> eks, keys;
    for (int i = 0; i < 25; ++i) {
        auto r = DmHandshakeService::initiateHandshake(
            alice.priv, bob.identityDh.pub, bob.spk.pub, true, bob.opk.pub, false);
        eks.insert(r.ephemeralPublicKey);
        keys.insert(r.sessionKey);
    }

    QCOMPARE(eks.size(), 25);
    QCOMPARE(keys.size(), 25);
}

void TestDmHandshake::verifyBundle_acceptsConsistentBundle() {
    Fixture f(true);
    f.verify();                              // must not throw
    Fixture noOpk(false);
    noOpk.verify();
}

void TestDmHandshake::verifyBundle_rejectsForgedSpkSignature() {
    Fixture f(true);
    f.spkSignature[0] = static_cast<char>(f.spkSignature[0] ^ 0x01);
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);  // server still vouches
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsSpkSignedByWrongIdentity() {
    Fixture f(true);
    const SignPair attacker = signPair();
    f.spkSignature = sign(f.spkMessage(), attacker.priv);
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsForgedServerSignature() {
    Fixture f(true);
    f.serverSignature[0] = static_cast<char>(f.serverSignature[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsServerSignatureFromAnotherServer() {
    // The pinned TOFU key is what makes this meaningful: a bundle signed by
    // some other server must not be accepted for this one.
    Fixture f(true);
    const SignPair otherServer = signPair();
    f.serverSignature = sign(f.signedPayload(), otherServer.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsAlteredUserId() {
    Fixture f(true);
    f.userId = QByteArray("9999");
    f.spkSignature = sign(f.spkMessage(), f.identitySign.priv);   // the prekey is fine for 9999...
    try {
        f.verify();
        QFAIL("a bundle the server signed for another id was accepted");
    } catch (const std::runtime_error& e) {
        QVERIFY2(QByteArray(e.what()).startsWith("Server signature"), e.what());  // ...the server's word is not
    }
}

void TestDmHandshake::verifyBundle_rejectsAlteredTimestamp() {
    Fixture f(true);
    f.timestampMs += 1;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

// Before protocol 52 the signed prekey was signed as its bare public key.
void TestDmHandshake::verifyBundle_rejectsUntaggedSpkSignature() {
    Fixture f(true);
    f.spkSignature = sign(f.spk.pub, f.identitySign.priv);
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

// A server handing out someone's real identity and prekey as another account's:
// it can sign the bundle, but not the prekey for that account.
void TestDmHandshake::verifyBundle_rejectsSpkSignedForAnotherAccount() {
    Fixture f(true);
    f.userId = QByteArray("5151");
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

// The same account id on a linked server is somebody else.
void TestDmHandshake::verifyBundle_rejectsSpkSignedForAnotherServer() {
    Fixture f(true);
    const SignPair otherServer = signPair();
    f.spkSignature = sign(synapsys::network::signedPrekeyMessage(otherServer.pub, f.userId, f.spkKeyId, f.spk.pub),
                          f.identitySign.priv);
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

void TestDmHandshake::verifyBundle_rejectsSpkUnderAnotherKeyId() {
    Fixture f(true);
    f.spkKeyId += 1;
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, f.verify());
}

// What a device makes, end to end: generated, then checked as a peer checks it.
void TestDmHandshake::generatedSignedPrekeyPassesVerification() {
    Fixture f(true);
    const PrekeyService::SignedPrekey spk =
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, f.userId);
    f.spk.pub = spk.publicKey;
    f.spkKeyId = spk.keyId;
    f.spkSignature = spk.signature;
    f.serverSignature = sign(f.signedPayload(), f.serverIdentity.priv);
    f.verify();                              // must not throw
}

// What decides at sign-in that a stored prekey is replaced.
void TestDmHandshake::signatureMatchesOnlyItsServerAndAccount() {
    Fixture f(true);
    const PrekeyService::SignedPrekey spk =
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, f.userId);
    QVERIFY(PrekeyService::signatureMatches(spk, f.identitySign.pub, f.serverIdentity.pub, f.userId));
    QVERIFY(!PrekeyService::signatureMatches(spk, f.identitySign.pub, signPair().pub, f.userId));
    QVERIFY(!PrekeyService::signatureMatches(spk, f.identitySign.pub, f.serverIdentity.pub, QByteArray("5151")));
    QVERIFY(!PrekeyService::signatureMatches(spk, signPair().pub, f.serverIdentity.pub, f.userId));

    // One signed as before protocol 52: its bare public key.
    PrekeyService::SignedPrekey old = spk;
    old.signature = sign(old.publicKey, f.identitySign.priv);
    QVERIFY(!PrekeyService::signatureMatches(old, f.identitySign.pub, f.serverIdentity.pub, f.userId));
}

void TestDmHandshake::generateSignedPrekeyRefusesAMissingAccount() {
    Fixture f(true);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        PrekeyService::generateSignedPrekey(f.identitySign.priv, f.serverIdentity.pub, QByteArray("0")));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        PrekeyService::generateSignedPrekey(f.identitySign.priv, QByteArray(), f.userId));
}

QTEST_APPLESS_MAIN(TestDmHandshake)
#include "tst_dmhandshake.moc"
