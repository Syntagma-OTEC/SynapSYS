#include <QtTest>

#include "src/ui/components/elements/Markdown/CodeHighlighter.h"

using CodeHighlighter::Kind;

class TestCodeHighlighter : public QObject {
    Q_OBJECT

    /** @brief The kind of the token covering a character, or -1 for none. */
    static int kindAt(const QVector<CodeHighlighter::Token>& tokens, int pos) {
        for (const auto& t : tokens)
            if (pos >= t.start && pos < t.start + t.length) return static_cast<int>(t.kind);
        return -1;
    }

    static int kindOf(const QString& code, const QString& lang, const QString& needle, int offset = 0) {
        return kindAt(CodeHighlighter::tokenize(code, lang), code.indexOf(needle) + offset);
    }

private slots:
    void cHasDirectivesTypesStringsAndCalls() {
        const QString code = QStringLiteral("#include <stdio.h>\n\nint main (void) {\n    printf(\"Hello World\\n\"); // hi\n}");

        QCOMPARE(kindOf(code, "c", "#include"), int(Kind::Preprocessor));
        QCOMPARE(kindOf(code, "c", "<stdio.h>"), int(Kind::String));
        QCOMPARE(kindOf(code, "c", "int"), int(Kind::Type));
        QCOMPARE(kindOf(code, "c", "void"), int(Kind::Type));
        QCOMPARE(kindOf(code, "c", "main"), int(Kind::Function));
        QCOMPARE(kindOf(code, "c", "printf"), int(Kind::Function));
        QCOMPARE(kindOf(code, "c", "Hello"), int(Kind::String));
        QCOMPARE(kindOf(code, "c", "// hi"), int(Kind::Comment));
        QCOMPARE(kindOf(code, "c", "{"), -1);
    }

    void pythonHasTripleQuotesDecoratorsAndLiterals() {
        const QString code = QStringLiteral("@cache\ndef f(x):\n    \"\"\"doc\nstring\"\"\"\n    return None  # done");

        QCOMPARE(kindOf(code, "py", "@cache"), int(Kind::Function));
        QCOMPARE(kindOf(code, "py", "def"), int(Kind::Keyword));
        QCOMPARE(kindOf(code, "py", "string"), int(Kind::String));
        QCOMPARE(kindOf(code, "py", "None"), int(Kind::Literal));
        QCOMPARE(kindOf(code, "py", "# done"), int(Kind::Comment));
    }

    void sqlIsCaseless() {
        const QString code = QStringLiteral("SELECT id FROM users WHERE name = 'x' -- why");

        QCOMPARE(kindOf(code, "sql", "SELECT"), int(Kind::Keyword));
        QCOMPARE(kindOf(code, "sql", "WHERE"), int(Kind::Keyword));
        QCOMPARE(kindOf(code, "sql", "'x'"), int(Kind::String));
        QCOMPARE(kindOf(code, "sql", "-- why"), int(Kind::Comment));
        QCOMPARE(kindOf(code, "sql", "users"), -1);
    }

    void numbersAreNotPartOfNames() {
        const QString code = QStringLiteral("let x1 = 0x1F + 2.5e-3;");

        QCOMPARE(kindOf(code, "rust", "0x1F"), int(Kind::Number));
        QCOMPARE(kindOf(code, "rust", "2.5e-3", 4), int(Kind::Number));
        QCOMPARE(kindOf(code, "rust", "x1", 1), -1);
    }

    void blockCommentsSpanLines() {
        const QString code = QStringLiteral("/* one\ntwo */ int x;");
        QCOMPARE(kindOf(code, "cpp", "two"), int(Kind::Comment));
        QCOMPARE(kindOf(code, "cpp", "int"), int(Kind::Type));
    }

    void shellVariablesAndDiffLines() {
        QCOMPARE(kindOf(QStringLiteral("echo \"$HOME\" $USER"), "bash", "$USER"), int(Kind::Type));

        const QString diff = QStringLiteral("--- a/x\n+++ b/x\n-old\n+new\n same");
        QCOMPARE(kindOf(diff, "diff", "-old"), int(Kind::Deleted));
        QCOMPARE(kindOf(diff, "diff", "+new"), int(Kind::Inserted));
        QCOMPARE(kindOf(diff, "diff", " same", 1), -1);
    }

    void markupTagsAttributesAndStrings() {
        const QString code = QStringLiteral("<a href=\"x\">hi</a><!-- c -->");

        QCOMPARE(kindOf(code, "html", "a href", 0), int(Kind::Keyword));
        QCOMPARE(kindOf(code, "html", "href"), int(Kind::Type));
        QCOMPARE(kindOf(code, "html", "\"x\""), int(Kind::String));
        QCOMPARE(kindOf(code, "html", "<!--"), int(Kind::Comment));
        QCOMPARE(kindOf(code, "html", "hi"), -1);
    }

    void unknownLanguagesAreLeftAlone() {
        QVERIFY(!CodeHighlighter::supports(QStringLiteral("brainfuck")));
        QVERIFY(CodeHighlighter::tokenize(QStringLiteral("int x;"), QStringLiteral("")).isEmpty());
        QVERIFY(CodeHighlighter::supports(QStringLiteral("CPP title=x")));
    }

    void anUnterminatedStringStopsAtTheLine() {
        const QString code = QStringLiteral("x = \"open\ny = 2");
        QCOMPARE(kindOf(code, "py", "y = 2"), -1);
        QCOMPARE(kindOf(code, "py", "2"), int(Kind::Number));
    }
};

QTEST_APPLESS_MAIN(TestCodeHighlighter)
#include "tst_codehighlighter.moc"
