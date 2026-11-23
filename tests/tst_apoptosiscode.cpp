/**
 * @file tst_apoptosiscode.cpp
 * @brief Making an Apoptosis Code, and the rules one chosen by hand is held to.
 *
 * Only the app sees both the code and the password, so these checks are the
 * only ones that keep a code from being taken for the password.
 */

#include <QtTest>
#include <QSet>
#include <sodium.h>

#include "src/crypto/ApoptosisCode.h"

using namespace synapsys::utils;

class TestApoptosisCode : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QVERIFY(sodium_init() >= 0); }

    void aGeneratedCodeMeetsThePasswordRulesAndNeverRepeats() {
        QSet<QString> seen;
        for (int i = 0; i < 200; ++i) {
            const QString code = newApoptosisCode();
            QCOMPARE(code.size(), kGeneratedCodeLength);
            QVERIFY2(checkPassword(code, QString()).passes(), qPrintable(code));

            // None of the characters that are misread for each other.
            for (const QChar c : code) QVERIFY2(!QStringLiteral("0O1lI").contains(c), qPrintable(code));
            seen.insert(code);
        }
        QCOMPARE(seen.size(), 200);
    }

    void distanceIgnoresCaseAndStopsAtItsCap() {
        QCOMPARE(caselessDistance(QStringLiteral("Secret-77!"), QStringLiteral("sECRET-77!")), 0);
        QCOMPARE(caselessDistance(QStringLiteral("Secret-77!"), QStringLiteral("Secret-78!")), 1);
        QCOMPARE(caselessDistance(QStringLiteral("Secret-77!"), QStringLiteral("Secret-7!")), 1);
        QCOMPARE(caselessDistance(QStringLiteral("abc"), QStringLiteral("xyz")), 3);
        QCOMPARE(caselessDistance(QStringLiteral("short"), QString(500, QLatin1Char('a'))), kMinCodeDistance);
        QCOMPARE(caselessDistance(QString(), QStringLiteral("ab")), 2);
    }

    void aChosenCodeIsHeldToEveryRule() {
        const QString password = QStringLiteral("Fresh-Pass-2026!");
        const QString good = QStringLiteral("Quiet-River-77?");
        QVERIFY(checkApoptosisCode(good, good, password, QStringLiteral("sam")).passes());

        // The password itself, in any case, or barely changed.
        QVERIFY(!checkApoptosisCode(password, password, password, {}).notPassword);
        const QString caseChange = QStringLiteral("fRESH-pASS-2026!");
        CodeCheck check = checkApoptosisCode(caseChange, caseChange, password, {});
        QVERIFY(!check.notPassword && !check.farEnough && !check.passes());
        const QString twoOff = QStringLiteral("Fresh-Pass-2028?");
        QVERIFY(!checkApoptosisCode(twoOff, twoOff, password, {}).farEnough);
        const QString threeOff = QStringLiteral("Fresh-Pass-2091?");
        QVERIFY(checkApoptosisCode(threeOff, threeOff, password, {}).farEnough);

        // Typed differently the second time; too weak; the owner's other code.
        QVERIFY(!checkApoptosisCode(good, good + QLatin1Char('x'), password, {}).matches);
        QVERIFY(!checkApoptosisCode(QStringLiteral("abc"), QStringLiteral("abc"), password, {}).meetsRules);
        QVERIFY(!checkApoptosisCode(good, good, password, {}, QStringLiteral("quiet-river-77?")).notOtherCode);
        QVERIFY(checkApoptosisCode(good, good, password, {}, QStringLiteral("Other-Code-55#")).passes());

        // Nothing typed is never a pass.
        QVERIFY(!checkApoptosisCode(QString(), QString(), password, {}).passes());
    }
};

QTEST_GUILESS_MAIN(TestApoptosisCode)
#include "tst_apoptosiscode.moc"
