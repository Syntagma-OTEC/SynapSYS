/**
 * @file tst_linkwords.cpp
 * @brief The six link words: made from the BIP39 list, read however typed, completed from a prefix.
 */

#include <QtTest>
#include <sodium.h>

#include "src/crypto/Bip39.h"
#include "src/crypto/LinkWords.h"

using synapsys::crypto::LinkWords;

class TestLinkWords : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    void sixWordsFromTheList() {
        const QStringList words = LinkWords::generate();
        QCOMPARE(words.size(), LinkWords::kWordCount);
        for (const QString& w : words) QVERIFY(synapsys::crypto::bip39Index(w) >= 0);
        QVERIFY(LinkWords::isValid(words));
        QVERIFY(LinkWords::generate() != LinkWords::generate());
    }

    void readHoweverTyped() {
        const QStringList typed = { QStringLiteral("  Abandon "), QStringLiteral("ABILITY able"),
                                    QStringLiteral("about"), QString(), QStringLiteral("above\tabsent") };
        const QStringList norm = LinkWords::normalize(typed);
        QCOMPARE(norm, QStringList({ "abandon", "ability", "able", "about", "above", "absent" }));
        QVERIFY(LinkWords::isValid(typed));
        QCOMPARE(LinkWords::secret(typed), QByteArrayLiteral("abandon ability able about above absent"));
    }

    void invalidSetsAreRefused() {
        QVERIFY(!LinkWords::isValid({ "abandon", "ability", "able", "about", "above" }));
        QVERIFY(!LinkWords::isValid({ "abandon", "ability", "able", "about", "above", "absent", "absorb" }));
        QVERIFY(!LinkWords::isValid({ "abandon", "ability", "able", "about", "above", "notaword" }));
        QVERIFY(LinkWords::secret({ "abandon" }).isEmpty());
        QVERIFY(LinkWords::isWord(QStringLiteral(" Zoo ")));
        QVERIFY(!LinkWords::isWord(QStringLiteral("zo")));
    }

    void completions() {
        QCOMPARE(LinkWords::completions(QStringLiteral("aba")), QStringList({ "abandon" }));
        QCOMPARE(LinkWords::completions(QStringLiteral("ZO")), QStringList({ "zone", "zoo" }));
        QVERIFY(LinkWords::completions(QString()).isEmpty());
        QVERIFY(LinkWords::completions(QStringLiteral("qqq")).isEmpty());
        QCOMPARE(LinkWords::completions(QStringLiteral("a"), 3).size(), 3);

        QCOMPARE(LinkWords::uniqueCompletion(QStringLiteral("aban")), QStringLiteral("abandon"));
        QVERIFY(LinkWords::uniqueCompletion(QStringLiteral("ab")).isEmpty());

        // Every word is known by its first four letters.
        for (int i = 0; i < synapsys::crypto::kBip39WordCount; ++i) {
            const QString w = synapsys::crypto::bip39Word(i);
            const QString completed = LinkWords::uniqueCompletion(w.left(4));
            if (completed.isEmpty()) QVERIFY2(w.size() <= 4, qPrintable(w));   // "act" opens "action" too
            else QCOMPARE(completed, w);
        }
    }

    void listLookups() {
        QCOMPARE(synapsys::crypto::bip39Word(0), QStringLiteral("abandon"));
        QCOMPARE(synapsys::crypto::bip39Word(2047), QStringLiteral("zoo"));
        QVERIFY(synapsys::crypto::bip39Word(2048).isEmpty());
        QCOMPARE(synapsys::crypto::bip39Index(QStringLiteral("zoo")), 2047);
        QCOMPARE(synapsys::crypto::bip39Index(QStringLiteral("Zoo")), -1);
        for (int i = 0; i < synapsys::crypto::kBip39WordCount; ++i)
            QCOMPARE(synapsys::crypto::bip39Index(synapsys::crypto::bip39Word(i)), i);
    }
};

QTEST_MAIN(TestLinkWords)
#include "tst_linkwords.moc"
