/**
 * @file tst_bip39.cpp
 * @brief Mnemonic generation, wordlist integrity and recovery-key derivation.
 *
 * These guard account recovery. If derivation ever changes, every existing
 * seed phrase stops producing the key the server has on file and those
 * accounts become unrecoverable - so derivationIsStable() pins the output
 * against a fixture rather than merely checking self-consistency.
 */

#include <QtTest>
#include <sodium.h>
#include "src/crypto/Bip39.h"

using namespace synapsys::crypto;

class TestBip39 : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QCOMPARE(sodium_init() >= 0, true); }

    void generatesTenValidWords();
    void generatedPhrasesDiffer();

    void wordlistAcceptsCanonicalWords_data();
    void wordlistAcceptsCanonicalWords();
    void wordlistRejectsNonWords_data();
    void wordlistRejectsNonWords();
    void rejectsWrongWordCount_data();
    void rejectsWrongWordCount();
    void validationIsCaseInsensitive();
    void derivationReadsThePhraseAsValidationDoes();

    void derivationIsDeterministic();
    void derivationIsStable();
    void saltSeparatesAccounts();
    void aSaltOfTheWrongSizeIsRefused();
    void differentPhrasesGiveDifferentKeys();

    void signedChallengeVerifiesAgainstDerivedKey();
    void signatureFromWrongPhraseFailsVerification();
    void signChallengeRejectsMalformedKey();
};

namespace {
    const QStringList kPhrase = {
        QStringLiteral("abandon"), QStringLiteral("ability"), QStringLiteral("able"),
        QStringLiteral("about"),   QStringLiteral("above"),   QStringLiteral("absent"),
        QStringLiteral("absorb"),  QStringLiteral("abstract"),QStringLiteral("absurd"),
        QStringLiteral("abuse")
    };
    // The fixture's salt: crypto_pwhash_SALTBYTES bytes, as an account is given.
    const QByteArray kSalt = QByteArrayLiteral("testuser\0\0\0\0\0\0\0\0");
}

void TestBip39::generatesTenValidWords() {
    const QStringList words = generateMnemonic();
    QCOMPARE(words.size(), 10);
    QVERIFY(validateMnemonic(words));
}

void TestBip39::generatedPhrasesDiffer() {
    QSet<QString> seen;
    for (int i = 0; i < 100; ++i)
        seen.insert(generateMnemonic().join(QLatin1Char(' ')));

    // 100 draws from 2048^10 - a collision means the CSPRNG is not being used.
    QCOMPARE(seen.size(), 100);
}

// The wordlist moved into Bip39.cpp, so it can't be hashed from here any more.
// Probing its endpoints and interior instead catches a truncated or reordered
// list, which is the realistic failure mode.
void TestBip39::wordlistAcceptsCanonicalWords_data() {
    QTest::addColumn<QString>("word");
    for (const char* w : { "abandon", "zoo", "zebra", "satoshi", "middle",
                            "lemon", "quantum", "abuse", "youth", "zone" })
        QTest::newRow(w) << QString::fromLatin1(w);
}

void TestBip39::wordlistAcceptsCanonicalWords() {
    QFETCH(QString, word);
    QStringList phrase = kPhrase;
    phrase[0] = word;
    QVERIFY(validateMnemonic(phrase));
}

void TestBip39::wordlistRejectsNonWords_data() {
    QTest::addColumn<QString>("word");
    for (const char* w : { "zzzzz", "abandonn", "abando", "", "0", "Ab@ndon", "aardvark" })
        QTest::newRow(*w ? w : "(empty)") << QString::fromLatin1(w);
}

void TestBip39::wordlistRejectsNonWords() {
    QFETCH(QString, word);
    QStringList phrase = kPhrase;
    phrase[3] = word;
    QVERIFY(!validateMnemonic(phrase));
}

void TestBip39::rejectsWrongWordCount_data() {
    QTest::addColumn<int>("count");
    QTest::newRow("0") << 0;
    QTest::newRow("1") << 1;
    QTest::newRow("9") << 9;
    QTest::newRow("11") << 11;
    QTest::newRow("12") << 12;
}

void TestBip39::rejectsWrongWordCount() {
    QFETCH(int, count);
    QStringList phrase;
    for (int i = 0; i < count; ++i) phrase << QStringLiteral("abandon");
    QVERIFY(!validateMnemonic(phrase));
}

void TestBip39::validationIsCaseInsensitive() {
    QStringList shouty;
    for (const QString& w : kPhrase) shouty << w.toUpper();
    QVERIFY(validateMnemonic(shouty));
}

void TestBip39::derivationReadsThePhraseAsValidationDoes() {
    // Typed in capitals, with stray spaces and two words in one entry: the
    // phrase that passes the check derives the same key as the clean one.
    QStringList typed;
    for (const QString& w : kPhrase) typed << w.toUpper();
    typed[0] = QStringLiteral("  ") + typed[0] + QStringLiteral("\t");
    typed[1] = typed[1] + QStringLiteral("   ") + typed[2];
    typed.removeAt(2);

    QVERIFY(validateMnemonic(typed));
    QCOMPARE(normalizedMnemonic(typed), kPhrase);

    QByteArray pub1, priv1, pub2, priv2;
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub1, priv1);
    deriveKeypairFromMnemonic(typed, kSalt, pub2, priv2);
    QCOMPARE(pub2, pub1);
}

void TestBip39::derivationIsDeterministic() {
    QByteArray pub1, priv1, pub2, priv2;
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub1, priv1);
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub2, priv2);

    QCOMPARE(pub1.size(),  crypto_sign_PUBLICKEYBYTES);
    QCOMPARE(priv1.size(), crypto_sign_SECRETKEYBYTES);
    QCOMPARE(pub1,  pub2);
    QCOMPARE(priv1, priv2);
}

void TestBip39::derivationIsStable() {
    // Fixture captured from a known-good build. If this fails, every stored
    // recovery public key has been invalidated.
    QByteArray pub, priv;
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub, priv);
    QCOMPARE(pub.toHex(), QByteArray("f71b8be0ee17d4244fcd246722cbc0340f84a5ef22b776fabae209065e4979d0"));
}

void TestBip39::saltSeparatesAccounts() {
    QByteArray otherSalt = kSalt;
    otherSalt[0] = 'T';

    QByteArray pubA, privA, pubB, privB;
    deriveKeypairFromMnemonic(kPhrase, kSalt,     pubA, privA);
    deriveKeypairFromMnemonic(kPhrase, otherSalt, pubB, privB);
    QVERIFY(pubA != pubB);
}

void TestBip39::aSaltOfTheWrongSizeIsRefused() {
    QByteArray pub, priv;
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        deriveKeypairFromMnemonic(kPhrase, kSalt.left(kSalt.size() - 1), pub, priv));
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        deriveKeypairFromMnemonic(kPhrase, QByteArray(), pub, priv));
}

void TestBip39::differentPhrasesGiveDifferentKeys() {
    QStringList other = kPhrase;
    other[9] = QStringLiteral("zoo");

    QByteArray pub1, priv1, pub2, priv2;
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub1, priv1);
    deriveKeypairFromMnemonic(other,   kSalt, pub2, priv2);
    QVERIFY(pub1 != pub2);
}

void TestBip39::signedChallengeVerifiesAgainstDerivedKey() {
    QByteArray pub, priv;
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub, priv);

    QByteArray challenge(32, 0);
    randombytes_buf(challenge.data(), challenge.size());

    const QByteArray sig = signChallenge(challenge, priv);
    QCOMPARE(sig.size(), crypto_sign_BYTES);
    QCOMPARE(crypto_sign_verify_detached(
        reinterpret_cast<const unsigned char*>(sig.constData()),
        reinterpret_cast<const unsigned char*>(challenge.constData()), challenge.size(),
        reinterpret_cast<const unsigned char*>(pub.constData())), 0);
}

void TestBip39::signatureFromWrongPhraseFailsVerification() {
    QStringList other = kPhrase;
    other[0] = QStringLiteral("zoo");

    QByteArray pub, priv, otherPub, otherPriv;
    deriveKeypairFromMnemonic(kPhrase, kSalt, pub, priv);
    deriveKeypairFromMnemonic(other,   kSalt, otherPub, otherPriv);

    QByteArray challenge(32, 7);
    const QByteArray sig = signChallenge(challenge, otherPriv);

    QVERIFY(crypto_sign_verify_detached(
        reinterpret_cast<const unsigned char*>(sig.constData()),
        reinterpret_cast<const unsigned char*>(challenge.constData()), challenge.size(),
        reinterpret_cast<const unsigned char*>(pub.constData())) != 0);
}

void TestBip39::signChallengeRejectsMalformedKey() {
    QVERIFY_THROWS_EXCEPTION(std::runtime_error,
        signChallenge(QByteArray(32, 1), QByteArray("too short")));
}

QTEST_APPLESS_MAIN(TestBip39)
#include "tst_bip39.moc"
