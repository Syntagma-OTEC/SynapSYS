/**
 * @file tst_passwordpolicy.cpp
 * @brief The rules a new password is held to, each on its own.
 *
 * The server cannot check a password it never sees, so these rules are the
 * only ones there are: a rule that lets a weak password through is not caught
 * anywhere else.
 */

#include <QtTest>
#include "src/utils/PasswordPolicy.h"

using namespace synapsys::utils;

class TestPasswordPolicy : public QObject {
    Q_OBJECT

private slots:
    void aGoodPasswordMeetsEveryRule() {
        const PasswordCheck check = checkPassword(QStringLiteral("Tq9!vR2#mLx"), QStringLiteral("misato"));
        QVERIFY(check.longEnough && check.mixedCase && check.digit && check.special && check.notUsername && check.notCommon);
        QVERIFY(check.passes());

        // A space is a character like any other, and so are letters beyond ASCII.
        QVERIFY(checkPassword(QStringLiteral("Grüne Wiese 7"), QString()).passes());
    }

    void eachRuleOnItsOwn() {
        QVERIFY(!checkPassword(QStringLiteral("Tq9!vR2"), QString()).longEnough);
        QVERIFY(!checkPassword(QString(129, QLatin1Char('a')), QString()).longEnough);

        // Counted as characters, not as the units a string is stored in.
        QVERIFY(checkPassword(QString::fromUcs4(U"\U0001F600\U0001F601\U0001F602\U0001F603\U0001F604\U0001F605\U0001F606\U0001F607"),
                              QString()).longEnough);

        QVERIFY(!checkPassword(QStringLiteral("tq9!vr2#mlx"), QString()).mixedCase);
        QVERIFY(!checkPassword(QStringLiteral("TQ9!VR2#MLX"), QString()).mixedCase);
        QVERIFY(!checkPassword(QStringLiteral("Tqx!vRz#mLx"), QString()).digit);
        QVERIFY(!checkPassword(QStringLiteral("Tq9xvR2kmLx"), QString()).special);
    }

    void theUsernameIsNotInIt() {
        QVERIFY(!checkPassword(QStringLiteral("Misato!2026x"), QStringLiteral("misato")).notUsername);
        QVERIFY(!checkPassword(QStringLiteral("x#MISATO9q"), QStringLiteral("Misato")).notUsername);

        // Unknown, or too short to mean anything inside a password.
        QVERIFY(checkPassword(QStringLiteral("Misato!2026x"), QString()).notUsername);
        QVERIFY(checkPassword(QStringLiteral("Bob#Lake9q"), QStringLiteral("bo")).notUsername);
    }

    void commonPasswordsAreKnownHoweverTheyAreDressed() {
        for (const char* weak : { "Password1!", "P@ssw0rd!2024", "Welcome1!", "Qwerty123!", "Summer2024!", "!QAZ2wsx",
                                  "1q2w3e4r!X", "Iloveyou2!", "MyPassword1!", "Passwort#123", "Abcd1234!", "Zxcvbnm1!",
                                  "W3lc0m3!!", "Aa1!Aa1!Aa1!", "Synapsys2026!" }) {
            QVERIFY2(isCommonPassword(QString::fromLatin1(weak)), weak);
            QVERIFY2(!checkPassword(QString::fromLatin1(weak), QString()).passes(), weak);
        }

        for (const char* fine : { "Tq9!vR2#mLx", "Tr0ub4dor&3", "correct Horse 7 staple", "Mpw!7zKe2" })
            QVERIFY2(!isCommonPassword(QString::fromLatin1(fine)), fine);
    }
};

QTEST_APPLESS_MAIN(TestPasswordPolicy)
#include "tst_passwordpolicy.moc"
