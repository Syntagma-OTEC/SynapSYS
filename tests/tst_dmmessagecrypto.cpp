/**
 * @file tst_dmmessagecrypto.cpp
 * @brief AEAD behaviour for direct messages (DM-v4): one body, one key envelope per device.
 *
 * Unlike NCCrypt this layer is real authenticated encryption, so every one of
 * these tamper cases must *throw*. The associated-data tests matter most: they
 * are what stops a relayed ciphertext being replayed into a different
 * conversation or to another device, re-dated by the server, renumbered
 * within its ratchet chain, or given another body under the same key envelope.
 */

#include <QtTest>
#include <sodium.h>
#include "src/crypto/DmMessageCrypto.h"

using synapsys::crypto::DmAddress;
using synapsys::crypto::DmMessageCrypto;
using Encrypted = DmMessageCrypto::Encrypted;

namespace {
    QByteArray freshKey() {
        QByteArray k(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, 0);
        randombytes_buf(k.data(), k.size());
        return k;
    }
    const QByteArray kServer(32, '\x5a');
    const QByteArray kOtherServer(32, '\x5b');
    const QString kDevFrom = QString(32, QLatin1Char('f'));
    const QString kDevTo = QString(32, QLatin1Char('1'));
    const QString kDevTo2 = QString(32, QLatin1Char('2'));
    const QString kDevOwn = QString(32, QLatin1Char('e'));
    const DmAddress kFrom { kServer, QStringLiteral("100"), kDevFrom };
    const DmAddress kTo   { kServer, QStringLiteral("200"), kDevTo };
    const qint64  kTs   = 1758000000000LL;

    /** @brief A plausible ratchet header to bind into the associated data. */
    synapsys::crypto::DmRatchet::Header makeHeader() {
        synapsys::crypto::DmRatchet::Header h;
        h.ratchetPublicKey    = QByteArray(32, '\x11');
        h.previousChainLength = 3;
        h.messageNumber       = 7;
        return h;
    }
    const auto kHdr = makeHeader();

    /** @brief One message as it travels to one device. */
    struct Sent {
        Encrypted body, key;
        QByteArray messageKey;
    };

    Sent send(const QString& text, const DmAddress& from = kFrom, const DmAddress& to = kTo,
              qint64 ts = kTs, const synapsys::crypto::DmRatchet::Header& hdr = kHdr) {
        Sent s;
        QByteArray bodyKey;
        s.body = DmMessageCrypto::sealBody(text, from, to, ts, bodyKey);
        s.messageKey = freshKey();
        s.key = DmMessageCrypto::sealKey(s.messageKey, bodyKey, from, to, ts, hdr, s.body);
        return s;
    }

    QString receive(const Sent& s, const DmAddress& from = kFrom, const DmAddress& to = kTo, qint64 ts = kTs,
                    const synapsys::crypto::DmRatchet::Header& hdr = kHdr) {
        const QByteArray bodyKey = DmMessageCrypto::openKey(s.messageKey, s.key, from, to, ts, hdr, s.body);
        return DmMessageCrypto::openBody(bodyKey, s.body, from, to, ts);
    }

    DmAddress withDevice(const DmAddress& a, const QString& device) { return { a.serverIdentityKey, a.userId, device }; }
}

class TestDmMessageCrypto : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QCOMPARE(sodium_init() >= 0, true); }

    void roundTrip_data();
    void roundTrip();

    void oneBodyForEveryDevice();
    void ownCopyCarriesTheConversationPeer();
    void aSwappedBodyIsDetected();
    void anotherDeviceIsDetected();

    void tamperedBodyThrows();
    void tamperedKeyEnvelopeThrows();
    void tamperedNonceThrows();
    void wrongMessageKeyThrows();
    void wrongBodyKeyThrows();
    void wrongSenderThrows();
    void wrongRecipientThrows();
    void wrongTimestampThrows();
    void sameIdOnAnotherServerThrows();
    void partyWithoutServerOrDeviceIsRefused();
    void noncesAndBodyKeysAreFresh();
    void oversizedBodyIsRefused();

    void alteredRatchetKeyThrows();
    void alteredMessageNumberThrows();
    void alteredPreviousChainLengthThrows();
};

void TestDmMessageCrypto::roundTrip_data() {
    QTest::addColumn<QString>("plain");
    QTest::newRow("ascii")   << QStringLiteral("hello");
    QTest::newRow("empty")   << QString();
    QTest::newRow("german")  << QStringLiteral("schöne Grüße");
    QTest::newRow("emoji")   << QStringLiteral("\U0001F389 \U0001F525");
    QTest::newRow("long")    << QString(4096, QLatin1Char('x'));
}

void TestDmMessageCrypto::roundTrip() {
    QFETCH(QString, plain);
    QCOMPARE(receive(send(plain)), plain);
}

// Sealed once; each device opens its own envelope, and only its own.
void TestDmMessageCrypto::oneBodyForEveryDevice() {
    QByteArray bodyKey;
    const Encrypted body = DmMessageCrypto::sealBody(QStringLiteral("to all"), kFrom, kTo, kTs, bodyKey);
    QCOMPARE(bodyKey.size(), DmMessageCrypto::kBodyKeyBytes);

    const DmAddress dev1 = kTo, dev2 = withDevice(kTo, kDevTo2);
    const QByteArray mk1 = freshKey(), mk2 = freshKey();
    const Encrypted e1 = DmMessageCrypto::sealKey(mk1, bodyKey, kFrom, dev1, kTs, kHdr, body);
    const Encrypted e2 = DmMessageCrypto::sealKey(mk2, bodyKey, kFrom, dev2, kTs, kHdr, body);

    QCOMPARE(DmMessageCrypto::openBody(DmMessageCrypto::openKey(mk1, e1, kFrom, dev1, kTs, kHdr, body), body, kFrom, kTo, kTs),
             QStringLiteral("to all"));
    QCOMPARE(DmMessageCrypto::openBody(DmMessageCrypto::openKey(mk2, e2, kFrom, dev2, kTs, kHdr, body), body, kFrom, kTo, kTs),
             QStringLiteral("to all"));

    // Device 1's envelope, delivered to device 2 (even with device 1's key).
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmMessageCrypto::openKey(mk1, e1, kFrom, dev2, kTs, kHdr, body));
}

// The copy for one's own other device: the body names the peer, the envelope the own device.
void TestDmMessageCrypto::ownCopyCarriesTheConversationPeer() {
    QByteArray bodyKey;
    const Encrypted body = DmMessageCrypto::sealBody(QStringLiteral("mine"), kFrom, kTo, kTs, bodyKey);
    const DmAddress ownDevice = withDevice(kFrom, kDevOwn);
    const QByteArray mk = freshKey();
    const Encrypted env = DmMessageCrypto::sealKey(mk, bodyKey, kFrom, ownDevice, kTs, kHdr, body);

    const QByteArray k = DmMessageCrypto::openKey(mk, env, kFrom, ownDevice, kTs, kHdr, body);
    QCOMPARE(DmMessageCrypto::openBody(k, body, kFrom, kTo, kTs), QStringLiteral("mine"));

    // Not readable as a message to oneself, nor as one to someone else.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmMessageCrypto::openBody(k, body, kFrom, kFrom, kTs));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::openBody(k, body, kFrom, DmAddress{ kServer, QStringLiteral("300"), {} }, kTs));
}

// A relay (or a sibling device, which knows K) that keeps a key envelope and hands over another body.
void TestDmMessageCrypto::aSwappedBodyIsDetected() {
    const Sent a = send(QStringLiteral("first"));
    const Sent b = send(QStringLiteral("second"));

    Sent swapped = a;
    swapped.body = b.body;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(swapped));

    // The envelope refuses it before any body key is handed out.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::openKey(a.messageKey, a.key, kFrom, kTo, kTs, kHdr, b.body));
}

void TestDmMessageCrypto::anotherDeviceIsDetected() {
    const Sent s = send(QStringLiteral("secret"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, withDevice(kTo, kDevTo2)));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, withDevice(kFrom, kDevOwn), kTo));
}

void TestDmMessageCrypto::tamperedBodyThrows() {
    Sent s = send(QStringLiteral("secret"));
    s.body.ciphertext[0] = static_cast<char>(s.body.ciphertext[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s));
}

void TestDmMessageCrypto::tamperedKeyEnvelopeThrows() {
    Sent s = send(QStringLiteral("secret"));
    s.key.ciphertext[0] = static_cast<char>(s.key.ciphertext[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s));
}

void TestDmMessageCrypto::tamperedNonceThrows() {
    Sent s = send(QStringLiteral("secret"));
    s.key.nonce[0] = static_cast<char>(s.key.nonce[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s));

    Sent t = send(QStringLiteral("secret"));
    t.body.nonce[0] = static_cast<char>(t.body.nonce[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(t));
}

void TestDmMessageCrypto::wrongMessageKeyThrows() {
    Sent s = send(QStringLiteral("secret"));
    s.messageKey = freshKey();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s));
}

void TestDmMessageCrypto::wrongBodyKeyThrows() {
    const Sent s = send(QStringLiteral("secret"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmMessageCrypto::openBody(freshKey(), s.body, kFrom, kTo, kTs));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmMessageCrypto::openBody(QByteArray(5, 'k'), s.body, kFrom, kTo, kTs));
}

// The next three are the replay/misdirection guards: the sender, recipient and
// timestamp are bound in as associated data, so changing any of them must fail
// authentication even though the keys and ciphertexts are untouched.
void TestDmMessageCrypto::wrongSenderThrows() {
    const Sent s = send(QStringLiteral("secret"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, DmAddress{ kServer, QStringLiteral("999"), kDevFrom }, kTo));
}

void TestDmMessageCrypto::wrongRecipientThrows() {
    const Sent s = send(QStringLiteral("secret"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, DmAddress{ kServer, QStringLiteral("999"), kDevTo }));
}

void TestDmMessageCrypto::wrongTimestampThrows() {
    const Sent s = send(QStringLiteral("secret"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, kTo, kTs + 1));

    // Even with the envelope opened at the right time, the body is bound too.
    const QByteArray k = DmMessageCrypto::openKey(s.messageKey, s.key, kFrom, kTo, kTs, kHdr, s.body);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, DmMessageCrypto::openBody(k, s.body, kFrom, kTo, kTs + 1));
}

// The same id on another server is another person: a relay between linked
// servers cannot pass one person's message off as another's.
void TestDmMessageCrypto::sameIdOnAnotherServerThrows() {
    const Sent s = send(QStringLiteral("secret"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, DmAddress{ kOtherServer, kFrom.userId, kDevFrom }, kTo));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, DmAddress{ kOtherServer, kTo.userId, kDevTo }));
}

void TestDmMessageCrypto::partyWithoutServerOrDeviceIsRefused() {
    QByteArray k;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::sealBody(QStringLiteral("x"), DmAddress{ QByteArray(), kFrom.userId, kDevFrom }, kTo, kTs, k));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::sealBody(QStringLiteral("x"), kFrom, DmAddress{ kServer, QString(), kDevTo }, kTs, k));

    // The body needs no device; the key envelope does, well-formed.
    const Encrypted body = DmMessageCrypto::sealBody(QStringLiteral("x"), withDevice(kFrom, {}), withDevice(kTo, {}), kTs, k);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::sealKey(freshKey(), k, withDevice(kFrom, {}), kTo, kTs, kHdr, body));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::sealKey(freshKey(), k, kFrom, withDevice(kTo, kDevTo.toUpper().replace('1', 'A')), kTs, kHdr, body));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::sealKey(freshKey(), QByteArray(16, 'k'), kFrom, kTo, kTs, kHdr, body));
}

void TestDmMessageCrypto::noncesAndBodyKeysAreFresh() {
    QSet<QByteArray> nonces, keys;
    for (int i = 0; i < 200; ++i) {
        QByteArray k;
        nonces.insert(DmMessageCrypto::sealBody(QStringLiteral("x"), kFrom, kTo, kTs, k).nonce);
        keys.insert(k);
    }
    QCOMPARE(nonces.size(), 200);
    QCOMPARE(keys.size(), 200);
}

void TestDmMessageCrypto::oversizedBodyIsRefused() {
    QByteArray k;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::sealBody(QString(DmMessageCrypto::kMaxBodyBytes, QLatin1Char('x')), kFrom, kTo, kTs, k));
    const QString justFits(DmMessageCrypto::kMaxBodyBytes - crypto_aead_xchacha20poly1305_ietf_ABYTES, QLatin1Char('x'));
    QCOMPARE(receive(send(justFits)), justFits);
}

void TestDmMessageCrypto::alteredRatchetKeyThrows() {
    const Sent s = send(QStringLiteral("secret"));

    // A relay swapping the ratchet key would have the recipient derive from the
    // wrong chain and discard keys it still needs.
    auto tampered = kHdr;
    tampered.ratchetPublicKey[0] = static_cast<char>(tampered.ratchetPublicKey[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, kTo, kTs, tampered));
}

void TestDmMessageCrypto::alteredMessageNumberThrows() {
    const Sent s = send(QStringLiteral("secret"));
    auto tampered = kHdr;
    tampered.messageNumber += 1;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, kTo, kTs, tampered));
}

void TestDmMessageCrypto::alteredPreviousChainLengthThrows() {
    const Sent s = send(QStringLiteral("secret"));

    // Inflating this is how you would make a peer derive and throw away a
    // thousand message keys it has not used yet.
    auto tampered = kHdr;
    tampered.previousChainLength = 900;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, receive(s, kFrom, kTo, kTs, tampered));
}

QTEST_APPLESS_MAIN(TestDmMessageCrypto)
#include "tst_dmmessagecrypto.moc"
