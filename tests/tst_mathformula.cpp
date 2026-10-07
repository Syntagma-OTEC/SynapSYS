/**
 * @file tst_mathformula.cpp
 * @brief What MicroTeX is and is not given, and what comes back.
 *
 * Formulas come from other people's messages. The cases that matter are the
 * ones that would let one message change how every other renders, hang the
 * client, or reach outside the formula.
 */

#include <QtTest>
#include <QGuiApplication>

#include "src/ui/components/elements/Markdown/MathFormula.h"

class TestMathFormula : public QObject {
    Q_OBJECT

    static MathFormula::Handle draw(const QString& tex, bool display = false) {
        return MathFormula::render(tex, 17, Qt::white, display);
    }

private slots:
    void ordinaryMathIsAccepted() {
        QVERIFY(MathFormula::acceptable(QStringLiteral("\\frac{a}{b} + \\sqrt[3]{x}")));
        QVERIFY(MathFormula::acceptable(QStringLiteral("x \\in [0, 1)")));                // an interval is not a group
        QVERIFY(MathFormula::acceptable(QStringLiteral("a \\leftarrow b \\rightarrow c")));  // arrows are not \\left
        QVERIFY(MathFormula::acceptable(QStringLiteral("\\left( \\frac{1}{2} \\right)")));
    }

    void definitionsAndGlobalStateAreRefused_data() {
        QTest::addColumn<QString>("tex");
        QTest::newRow("newcommand")        << QStringLiteral("\\newcommand{\\x}{\\x}\\x");
        QTest::newRow("renewcommand")      << QStringLiteral("\\renewcommand{\\frac}{nope}");
        QTest::newRow("newenvironment")    << QStringLiteral("\\newenvironment{e}{}{}");
        QTest::newRow("DeclareMathOperator") << QStringLiteral("\\DeclareMathOperator{\\sin}{x}");
        QTest::newRow("definecolor")       << QStringLiteral("\\definecolor{red}{rgb}{0,0,0}");
        QTest::newRow("includegraphics")   << QStringLiteral("\\includegraphics{/etc/passwd}");
        QTest::newRow("addfont")           << QStringLiteral("\\addfont{a}{b}");
        QTest::newRow("internal")          << QStringLiteral("\\array@@env{c}{x}");
        QTest::newRow("makeatletter")      << QStringLiteral("\\makeatletter");
    }
    void definitionsAndGlobalStateAreRefused() {
        QFETCH(QString, tex);

        QVERIFY(!MathFormula::acceptable(tex));
        QVERIFY(!draw(tex));
    }

    void unboundedSpansAndCountsAreRefused_data() {
        QTest::addColumn<QString>("tex");
        QTest::newRow("multirow")    << QStringLiteral("\\begin{array}{c}\\multirow{99999999}{*}{x}\\end{array}");
        QTest::newRow("multicolumn") << QStringLiteral("\\begin{array}{c}\\multicolumn{99999999}{c}{x}\\end{array}");
        QTest::newRow("hdotsfor")    << QStringLiteral("\\begin{matrix}a & b \\\\ \\hdotsfor{99999999}\\end{matrix}");
        QTest::newRow("roman")       << QStringLiteral("x = \\roman{999999999}");
        QTest::newRow("Roman")       << QStringLiteral("\\Roman{999999999} + 1");
    }
    void unboundedSpansAndCountsAreRefused() {
        QFETCH(QString, tex);

        // Refused before MicroTeX sees it, so the message shows the formula as
        // the code it was written as, and nothing is laid out or allocated.
        QVERIFY(!MathFormula::acceptable(tex));
        QVERIFY(!draw(tex));
        QVERIFY(!draw(tex, true));

        // Only these commands: their neighbours still render.
        QVERIFY(MathFormula::acceptable(QStringLiteral("\\begin{array}{c} x \\end{array}")));
    }

    void sizeAndNestingAreBounded() {
        QVERIFY(!MathFormula::acceptable(QString(MathFormula::kMaxLength + 1, QLatin1Char('x'))));

        const int deep = MathFormula::kMaxDepth + 1;
        QVERIFY(!MathFormula::acceptable(QString(deep, QLatin1Char('{')) + QString(deep, QLatin1Char('}'))));
        QVERIFY(MathFormula::acceptable(QString(deep - 1, QLatin1Char('{')) + QStringLiteral("x") + QString(deep - 1, QLatin1Char('}'))));

        QVERIFY(!MathFormula::acceptable(QStringLiteral("\\frac{1}{")));    // unbalanced
        QVERIFY(!MathFormula::acceptable(QStringLiteral("x}")));
        QVERIFY(!MathFormula::acceptable(QStringLiteral("   ")));
    }

    void aFormulaIsLaidOutWithADepth() {
        const MathFormula::Handle f = draw(QStringLiteral("\\frac{a}{b}"));
        QVERIFY(f);

        const QSizeF size = MathFormula::size(f);
        QVERIFY(size.width() > 0 && size.height() > 0);
        QVERIFY(MathFormula::descent(f) > 0);               // a fraction reaches below the baseline
        QVERIFY(MathFormula::descent(f) < size.height());

        // Display style sets it larger.
        QVERIFY(MathFormula::size(draw(QStringLiteral("\\sum_{i=1}^n i"), true)).height()
                > MathFormula::size(draw(QStringLiteral("\\sum_{i=1}^n i"), false)).height());
    }

    void anAbsurdSizeIsRefused() {
        QVERIFY(!draw(QStringLiteral("\\scalebox{400}{x}")));
    }

    void itExportsAsInlineSvg() {
        const QByteArray svg = MathFormula::toSvg(draw(QStringLiteral("x^2")));

        QVERIFY(svg.startsWith("<svg"));
        QVERIFY(!svg.contains("mm\""));
        QVERIFY(!svg.contains("<title>"));
        QVERIFY(svg.contains("<path"));
        QVERIFY(MathFormula::toSvg({}).isEmpty());
    }
};

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    TestMathFormula t;
    return QTest::qExec(&t, argc, argv);
}
#include "tst_mathformula.moc"
