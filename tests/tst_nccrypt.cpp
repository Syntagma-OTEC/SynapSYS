/**
 * @file tst_nccrypt.cpp
 * @brief Round-trip, wire-compatibility and Unicode-safety tests for NCCrypt.
 *
 * NCCrypt guards channel message content. A silent change to its algorithm
 * makes every message already stored in MongoDB permanently undecryptable,
 * and nothing about that failure is visible until a user scrolls back. The
 * regression vectors below are the defence: they are real ciphertexts
 * produced by a known-good build, and they must keep decrypting forever.
 */

#include <QtTest>
#include <string>
#include "src/shared/NCCrypt.h"

class TestNCCrypt : public QObject {
    Q_OBJECT

private slots:
    void roundTrip_data();
    void roundTrip();

    void storedCiphertextStillDecrypts_data();
    void storedCiphertextStillDecrypts();

    void ciphertextIsValidUtf8_data();
    void ciphertextIsValidUtf8();

    void nonceMakesEachCiphertextUnique();
    void wrongKeyDoesNotRecoverPlaintext();
    void truncatedCiphertextThrows();
};

void TestNCCrypt::roundTrip_data() {
    QTest::addColumn<uint>("key");
    QTest::addColumn<QByteArray>("plain");

    QTest::newRow("ascii")        << 0u          << QByteArray("hello world");
    QTest::newRow("empty")        << 7u          << QByteArray("");
    QTest::newRow("single char")  << 7u          << QByteArray("a");
    QTest::newRow("german")       << 1u          << QByteArray("Grüße aus Österreich");
    QTest::newRow("cyrillic")     << 42u         << QByteArray("Привет, как дела?");
    QTest::newRow("japanese")     << 99u         << QByteArray("日本語とひらがな");
    QTest::newRow("emoji")        << 305419896u  << QByteArray("\U0001F389\U0001F525 party");
    QTest::newRow("zwj emoji")    << 5u          << QByteArray("\U0001F468‍\U0001F469‍\U0001F467");
    QTest::newRow("key max")      << 4294967295u << QByteArray("boundary key");
    QTest::newRow("newlines")     << 3u          << QByteArray("line one\nline two\ttabbed");
    QTest::newRow("json-ish")     << 8u          << QByteArray("{\"a\":[1,2],\"b\":\"c\"}");
    QTest::newRow("markup")       << 77u         << QByteArray("<reply:1234567890123456789>hi <@42>, see <@7>");
}

void TestNCCrypt::roundTrip() {
    QFETCH(uint, key);
    QFETCH(QByteArray, plain);

    const std::string in = plain.toStdString();
    NCCrypt crypt(key);
    const std::string out = crypt.msgDecrypt(crypt.msgEncrypt(in));

    QCOMPARE(QByteArray::fromStdString(out), plain);
}

// ---------------------------------------------------------------------------
// Wire-compatibility fixtures. Each entry is { key, ciphertext, plaintext }
// captured from a known-good build. If any of these stops decrypting, the
// change under test has broken every message already in the database.
// ---------------------------------------------------------------------------
namespace {
    struct Vector { uint32_t key; const char* cipher; const char* plain; };
    const Vector kVectors[] = {
#include "nccrypt_vectors.inc"
    };
}

void TestNCCrypt::storedCiphertextStillDecrypts_data() {
    QTest::addColumn<uint>("key");
    QTest::addColumn<QByteArray>("cipher");
    QTest::addColumn<QByteArray>("plain");

    int i = 0;
    for (const Vector& v : kVectors) {
        QTest::newRow(qPrintable(QStringLiteral("vector %1").arg(i++)))
            << static_cast<uint>(v.key) << QByteArray(v.cipher) << QByteArray(v.plain);
    }
}

void TestNCCrypt::storedCiphertextStillDecrypts() {
    QFETCH(uint, key);
    QFETCH(QByteArray, cipher);
    QFETCH(QByteArray, plain);

    NCCrypt crypt(key);
    QCOMPARE(QByteArray::fromStdString(crypt.msgDecrypt(cipher.toStdString())), plain);
}

// ---------------------------------------------------------------------------
// The dense-index mapping exists so ciphertext can never contain a lone
// surrogate. If it could, Qt's strict UTF-8 decoder would substitute U+FFFD
// while the payload was being JSON-encoded and corrupt the message before it
// was ever sent - so this asserts the property directly.
// ---------------------------------------------------------------------------
void TestNCCrypt::ciphertextIsValidUtf8_data() { roundTrip_data(); }

void TestNCCrypt::ciphertextIsValidUtf8() {
    QFETCH(uint, key);
    QFETCH(QByteArray, plain);

    NCCrypt crypt(key);
    for (int attempt = 0; attempt < 50; ++attempt) {   // fresh random nonce each time
        const QByteArray cipher = QByteArray::fromStdString(crypt.msgEncrypt(plain.toStdString()));

        // A round trip through QString is exactly what the JSON layer does.
        QCOMPARE(QString::fromUtf8(cipher).toUtf8(), cipher);
        QVERIFY(!QString::fromUtf8(cipher).contains(QChar(0xFFFD)));
    }
}

void TestNCCrypt::nonceMakesEachCiphertextUnique() {
    NCCrypt crypt(12345u);
    const std::string plain = "the same input every time";

    QSet<QByteArray> seen;
    for (int i = 0; i < 200; ++i)
        seen.insert(QByteArray::fromStdString(crypt.msgEncrypt(plain)));

    QCOMPARE(seen.size(), 200);   // a repeat would mean the nonce is not random
}

void TestNCCrypt::wrongKeyDoesNotRecoverPlaintext() {
    const std::string plain = "channel key must matter";
    const std::string cipher = NCCrypt(1000u).msgEncrypt(plain);

    // NCCrypt is an obfuscation layer with no MAC, so a wrong key yields
    // garbage rather than an error. Assert it is at least not the plaintext.
    NCCrypt wrong(1001u);
    QVERIFY(wrong.msgDecrypt(cipher) != plain);
}

void TestNCCrypt::truncatedCiphertextThrows() {
    NCCrypt crypt(1u);
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, crypt.msgDecrypt(""));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, crypt.msgDecrypt("\x41"));  // one code point, header needs two

    // Every caller catches std::exception around a decrypt, so a broken
    // sequence must surface as one too, never as anything else.
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, crypt.msgDecrypt("\xC3"));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error, crypt.msgDecrypt("\x41\x42\xFF"));
}

QTEST_APPLESS_MAIN(TestNCCrypt)
#include "tst_nccrypt.moc"
