#include <QtTest>
#include <QTextBlock>
#include <QTextDocument>
#include <QTextLayout>

#include "src/ui/components/elements/Markdown/MarkdownHighlighter.h"

class TestMarkdownHighlighter : public QObject {
    Q_OBJECT

    QTextDocument doc_;
    MarkdownHighlighter* hl_ = nullptr;

    /** @brief The overlay format at one character of one line. */
    QTextCharFormat at(int line, int pos) const {
        const QTextBlock b = doc_.findBlockByNumber(line);
        QTextCharFormat f;

        for (const auto& r : b.layout()->formats())
            if (pos >= r.start && pos < r.start + r.length) f.merge(r.format);
        return f;
    }

    bool faded(int line, int pos) const {
        return at(line, pos).foreground().color().alpha() == 110;
    }

    void type(const QString& text) {
        doc_.setPlainText(text);
        hl_->rehighlight();
    }

private slots:
    void initTestCase() {
        QFont f;
        f.setPointSize(11);
        doc_.setDefaultFont(f);

        hl_ = new MarkdownHighlighter(&doc_);
        hl_->setColours(Qt::white, Qt::red, true);
        hl_->setMentionNames([] { return QStringList{ QStringLiteral("alice") }; });
    }

    void boldShowsBoldWithItsMarkersDimmed() {
        type(QStringLiteral("**bold** plain"));

        QCOMPARE(at(0, 3).fontWeight(), int(QFont::Bold));
        QVERIFY(faded(0, 0));
        QVERIFY(faded(0, 7));
        QVERIFY(at(0, 10).fontWeight() != QFont::Bold);
        QVERIFY2(!at(0, 3).fontItalic(), "bold was also taken for italic");
        QVERIFY(!at(0, 0).fontItalic());
    }

    void italicStrikeAndSpoiler() {
        type(QStringLiteral("*it* ~~gone~~ ||hush|| 2*3*4"));

        QVERIFY(at(0, 1).fontItalic());
        QVERIFY(at(0, 8).fontStrikeOut());
        QVERIFY(at(0, 17).background().style() != Qt::NoBrush);
        QVERIFY(!at(0, 25).fontItalic());
    }

    void nothingInsideCodeIsMarkdown() {
        type(QStringLiteral("`**x**` and\n```\n**y** @alice\n```\nafter **z**"));

        QVERIFY(at(0, 3).fontFixedPitch());
        QVERIFY(at(0, 3).fontWeight() != QFont::Bold);
        QVERIFY(at(2, 2).fontFixedPitch());
        QVERIFY(at(2, 2).fontWeight() != QFont::Bold);
        QCOMPARE(at(4, 8).fontWeight(), int(QFont::Bold));

        // A roster name inside a code block is code, not a mention.
        QVERIFY(at(2, 8).fontFixedPitch());
        QCOMPARE(at(2, 8).fontWeight(), at(2, 2).fontWeight());
    }

    void headingsAreBoldAndLarger() {
        type(QStringLiteral("# Title"));

        QCOMPARE(at(0, 3).fontWeight(), int(QFont::Bold));
        QVERIFY(at(0, 3).fontPointSize() > 11);
        QVERIFY(faded(0, 0));
    }

    void onlyRosterNamesAreMentions() {
        type(QStringLiteral("hi @alice and @bob"));
        QVERIFY(at(0, 4).background().style() != Qt::NoBrush);
        QCOMPARE(at(0, 15).background().style(), Qt::NoBrush);
    }

    void linksAndDoneTasks() {
        type(QStringLiteral("[text](https://x.example) https://y.example\n- [x] done\n- [ ] open"));

        QVERIFY(at(0, 2).fontUnderline());
        QVERIFY(faded(0, 10));
        QVERIFY(at(0, 30).fontUnderline());
        QVERIFY(at(1, 7).fontStrikeOut());
        QVERIFY(!at(2, 7).fontStrikeOut());
        QVERIFY(faded(1, 0));
    }

    void theTextItselfIsUntouched() {
        const QString typed = QStringLiteral("**bold** `code` ||s||");
        type(typed);
        QCOMPARE(doc_.toPlainText(), typed);
    }
};

static const int kOffscreen = (qputenv("QT_QPA_PLATFORM", "offscreen"), 0);
QTEST_MAIN(TestMarkdownHighlighter)
#include "tst_markdownhighlighter.moc"
