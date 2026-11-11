/**
 * @file tst_dmmessagecrypto.cpp
 * @brief AEAD behaviour for direct messages.
 *
 * Unlike NCCrypt this layer is real authenticated encryption, so every one of
 * these tamper cases must *throw*. The associated-data tests matter most: they
 * are what stops a relayed ciphertext being replayed into a different
 * conversation, re-dated by the server, or renumbered within its ratchet chain.
 */

#include <QtTest>
#include <sodium.h>
#include "src/utils/DmMessageCrypto.h"

using synapsys::crypto::DmAddress;
using synapsys::crypto::DmMessageCrypto;

namespace {
    QByteArray freshKey() {
        QByteArray k(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, 0);
        randombytes_buf(k.data(), k.size());
        return k;
    }
    const QByteArray kServer(32, '\x5a');
    const QByteArray kOtherServer(32, '\x5b');
    const DmAddress kFrom { kServer, QStringLiteral("100") };
    const DmAddress kTo   { kServer, QStringLiteral("200") };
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
}

class TestDmMessageCrypto : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QCOMPARE(sodium_init() >= 0, true); }

    void roundTrip_data();
    void roundTrip();

    void tamperedCiphertextThrows();
    void tamperedNonceThrows();
    void wrongKeyThrows();
    void wrongSenderThrows();
    void wrongRecipientThrows();
    void wrongTimestampThrows();
    void sameIdOnAnotherServerThrows();
    void partyWithoutServerIsRefused();
    void nonceIsFreshPerMessage();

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
    const QByteArray key = freshKey();

    auto enc = DmMessageCrypto::encrypt(key, plain, kFrom, kTo, kTs, kHdr);
    QCOMPARE(DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs, kHdr), plain);
}

void TestDmMessageCrypto::tamperedCiphertextThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QByteArray bad = enc.ciphertext;
    bad[0] = static_cast<char>(bad[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, bad, enc.nonce, kFrom, kTo, kTs, kHdr));
}

void TestDmMessageCrypto::tamperedNonceThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QByteArray bad = enc.nonce;
    bad[0] = static_cast<char>(bad[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, bad, kFrom, kTo, kTs, kHdr));
}

void TestDmMessageCrypto::wrongKeyThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(freshKey(), enc.ciphertext, enc.nonce, kFrom, kTo, kTs, kHdr));
}

// The next three are the replay/misdirection guards: the sender, recipient and
// timestamp are bound in as associated data, so changing any of them must fail
// authentication even though the key and ciphertext are untouched.
void TestDmMessageCrypto::wrongSenderThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce,
                                  DmAddress{ kServer, QStringLiteral("999") }, kTo, kTs, kHdr));
}

void TestDmMessageCrypto::wrongRecipientThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce,
                                  kFrom, DmAddress{ kServer, QStringLiteral("999") }, kTs, kHdr));
}

void TestDmMessageCrypto::wrongTimestampThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs + 1, kHdr));
}

// The same id on another server is another person: a relay between linked
// servers cannot pass one person's message off as another's.
void TestDmMessageCrypto::sameIdOnAnotherServerThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce,
                                  DmAddress{ kOtherServer, kFrom.userId }, kTo, kTs, kHdr));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce,
                                  kFrom, DmAddress{ kOtherServer, kTo.userId }, kTs, kHdr));
}

void TestDmMessageCrypto::partyWithoutServerIsRefused() {
    const QByteArray key = freshKey();
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::encrypt(key, QStringLiteral("x"), DmAddress{ QByteArray(), kFrom.userId }, kTo, kTs, kHdr));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::encrypt(key, QStringLiteral("x"), kFrom, DmAddress{ kServer, QString() }, kTs, kHdr));
}

void TestDmMessageCrypto::nonceIsFreshPerMessage() {
    const QByteArray key = freshKey();
    QSet<QByteArray> nonces;
    for (int i = 0; i < 200; ++i)
        nonces.insert(DmMessageCrypto::encrypt(key, QStringLiteral("x"), kFrom, kTo, kTs, kHdr).nonce);

    QCOMPARE(nonces.size(), 200);
}

void TestDmMessageCrypto::alteredRatchetKeyThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    // A relay swapping the ratchet key would have the recipient derive from the
    // wrong chain and discard keys it still needs.
    auto tampered = kHdr;
    tampered.ratchetPublicKey[0] = static_cast<char>(tampered.ratchetPublicKey[0] ^ 0x01);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs, tampered));
}

void TestDmMessageCrypto::alteredMessageNumberThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    auto tampered = kHdr;
    tampered.messageNumber += 1;

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs, tampered));
}

void TestDmMessageCrypto::alteredPreviousChainLengthThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs, kHdr);

    // Inflating this is how you would make a peer derive and throw away a
    // thousand message keys it has not used yet.
    auto tampered = kHdr;
    tampered.previousChainLength = 900;

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs, tampered));
}

QTEST_APPLESS_MAIN(TestDmMessageCrypto)
#include "tst_dmmessagecrypto.moc"
