/**
 * @file tst_textsanitize.cpp
 * @brief Someone else's name on one line: what goes, what becomes a space, where it is cut.
 *
 * Server names reach the trust question before the fingerprint the user is
 * asked to check, and other names go into sentences the client wrote; a line
 * break, a line separator or an invisible character in one could make it
 * pass for something else.
 */

#include <QtTest>
#include "src/content/TextSanitize.h"

using namespace synapsys;

class TestTextSanitize : public QObject {
    Q_OBJECT

private slots:
    void everyLineBreakBecomesASpace() {
        const QString breaks = QStringLiteral("a") + QChar(0x000A) + QStringLiteral("b") + QChar(0x000D)
                             + QStringLiteral("c") + QChar(0x0085) + QStringLiteral("d") + QChar(0x2028)
                             + QStringLiteral("e") + QChar(0x2029) + QStringLiteral("f") + QChar(0x0009)
                             + QStringLiteral("g") + QChar(0x001B) + QStringLiteral("h") + QChar(0x009B) + QStringLiteral("i");

        QCOMPARE(text::withoutControls(breaks), QStringLiteral("a b c d e f g h i"));
    }

    void invisibleCharactersGo() {
        const QString hidden = QStringLiteral("S") + QChar(0x202E) + QStringLiteral("Y") + QChar(0x2066)
                             + QStringLiteral("N") + QChar(0x061C) + QStringLiteral("T") + QChar(0x200B)
                             + QChar(0x200D) + QChar(0x2060) + QChar(0xFEFF) + QChar(0x00AD) + QStringLiteral(" HQ");
        QCOMPARE(text::withoutControls(hidden), QStringLiteral("SYNT HQ"));

        // Outside the basic plane too: the language tags are format characters.
        QCOMPARE(text::withoutControls(QStringLiteral("x") + QString::fromUcs4(U"\U000E0041") + QStringLiteral("y")),
                 QStringLiteral("xy"));

        // Ordinary letters and emoji are left alone.
        const QString fine = QStringLiteral("Café ") + QString::fromUcs4(U"\U0001F600") + QStringLiteral(" 東京");
        QCOMPARE(text::withoutControls(fine), fine);
    }

    void aServerNameIsOneShortLine() {
        const QString spoof = QStringLiteral("  Real Server\n\nFingerprint: 00:11:22 Trust it?  ");
        const QString shown = text::serverName(spoof);

        QVERIFY(!shown.contains(QLatin1Char('\n')));
        QVERIFY(!shown.contains(QChar(0x2028)));
        QCOMPARE(shown, QStringLiteral("Real Server Fingerprint: 00:11:22 Trust it?"));

        QVERIFY(text::serverName(QString(500, QLatin1Char('x'))).size() <= text::kServerNameMax);
        QVERIFY(text::serverName(QStringLiteral("\n\t ")).isEmpty());
    }

    void aBioKeepsItsOwnLineBreaksOnly() {
        const QString bio = QStringLiteral("first\r\nsecond") + QChar(0x2028) + QStringLiteral("third\n")
                          + QChar(0x202E) + QStringLiteral("fourth\tend\r");
        QCOMPARE(text::withoutControlsKeepingLines(bio, 190), QStringLiteral("first\nsecond third\nfourth end "));

        QCOMPARE(text::withoutControlsKeepingLines(QString(500, QLatin1Char('x')), 190).size(), 190);
        QCOMPARE(text::withoutControlsKeepingLines(QString(), 190), QString());
    }

    void cutsFallBetweenCharacters() {
        const QString emoji = QString::fromUcs4(U"\U0001F600");
        bool cut = false;

        QCOMPARE(text::leftCodePoints(QStringLiteral("ab") + emoji + emoji, 3, &cut), QStringLiteral("ab") + emoji);
        QVERIFY(cut);
        QCOMPARE(text::leftCodePoints(QStringLiteral("abc"), 3, &cut), QStringLiteral("abc"));
        QVERIFY(!cut);

        // A name of nothing but emoji, capped, is still whole emoji.
        QString many;
        for (int i = 0; i < 100; ++i) many += emoji;

        const QString capped = text::serverName(many);
        QVERIFY(capped.isValidUtf16());
        QCOMPARE(capped.size(), 2 * text::kServerNameMax);
        QVERIFY(!capped.back().isHighSurrogate());
    }
};

QTEST_APPLESS_MAIN(TestTextSanitize)
#include "tst_textsanitize.moc"
