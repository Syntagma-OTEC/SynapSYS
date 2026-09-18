/**
 * @file tst_dmmessagecrypto.cpp
 * @brief AEAD behaviour for direct messages.
 *
 * Unlike NCCrypt this layer is real authenticated encryption, so every one of
 * these tamper cases must *throw*. The associated-data tests matter most: they
 * are what stops a relayed ciphertext being replayed into a different
 * conversation or re-dated by the server.
 */

#include <QtTest>
#include <sodium.h>
#include "src/utils/DmMessageCrypto.h"

using synapsys::crypto::DmMessageCrypto;

namespace {
    QByteArray freshKey() {
        QByteArray k(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, 0);
        randombytes_buf(k.data(), k.size());
        return k;
    }
    const QString kFrom = QStringLiteral("100");
    const QString kTo   = QStringLiteral("200");
    const qint64  kTs   = 1758000000000LL;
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
    void nonceIsFreshPerMessage();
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

    auto enc = DmMessageCrypto::encrypt(key, plain, kFrom, kTo, kTs);
    QCOMPARE(DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs), plain);
}

void TestDmMessageCrypto::tamperedCiphertextThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs);

    QByteArray bad = enc.ciphertext;
    bad[0] = static_cast<char>(bad[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, bad, enc.nonce, kFrom, kTo, kTs));
}

void TestDmMessageCrypto::tamperedNonceThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs);

    QByteArray bad = enc.nonce;
    bad[0] = static_cast<char>(bad[0] ^ 0x01);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, bad, kFrom, kTo, kTs));
}

void TestDmMessageCrypto::wrongKeyThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(freshKey(), enc.ciphertext, enc.nonce, kFrom, kTo, kTs));
}

// The next three are the replay/misdirection guards: the sender, recipient and
// timestamp are bound in as associated data, so changing any of them must fail
// authentication even though the key and ciphertext are untouched.
void TestDmMessageCrypto::wrongSenderThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce,
                                  QStringLiteral("999"), kTo, kTs));
}

void TestDmMessageCrypto::wrongRecipientThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce,
                                  kFrom, QStringLiteral("999"), kTs));
}

void TestDmMessageCrypto::wrongTimestampThrows() {
    const QByteArray key = freshKey();
    auto enc = DmMessageCrypto::encrypt(key, QStringLiteral("secret"), kFrom, kTo, kTs);

    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        DmMessageCrypto::decrypt(key, enc.ciphertext, enc.nonce, kFrom, kTo, kTs + 1));
}

void TestDmMessageCrypto::nonceIsFreshPerMessage() {
    const QByteArray key = freshKey();
    QSet<QByteArray> nonces;
    for (int i = 0; i < 200; ++i)
        nonces.insert(DmMessageCrypto::encrypt(key, QStringLiteral("x"), kFrom, kTo, kTs).nonce);

    QCOMPARE(nonces.size(), 200);
}

QTEST_APPLESS_MAIN(TestDmMessageCrypto)
#include "tst_dmmessagecrypto.moc"
