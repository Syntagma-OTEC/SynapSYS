#include <QtTest>
#include <QAbstractTextDocumentLayout>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextList>
#include <QTextTable>

#include "src/ui/components/elements/Markdown/MessageDocument.h"

class TestMessageDocument : public QObject {
    Q_OBJECT

    MessageDocument::Style style() const {
        MessageDocument::Style s;
        s.font = QFont(QStringLiteral("Sans"), 11);
        s.text = Qt::white; s.link = Qt::cyan; s.mention = Qt::red; s.mentionText = Qt::white;
        s.codeBackground = Qt::darkGray; s.rule = Qt::gray; s.spoiler = Qt::black;
        return s;
    }

    static QString nameFor(quint64 id) { return id == 11 ? QStringLiteral("alice") : QStringLiteral("unknown"); }

    MessageDocument::Built build(const QString& body, bool everyone = false) const {
        return MessageDocument::build(body, nameFor, everyone, style(), 400);
    }

    static QTextCharFormat formatAt(QTextDocument* doc, const QString& needle) {
        const int pos = doc->toPlainText().indexOf(needle);
        QTextCursor c(doc);
        c.setPosition(pos + 1);
        return c.charFormat();
    }

private slots:
    void emphasisAndHeadingsRender() {
        const auto b = build(QStringLiteral("# Title\n\n**bold** *italic* ~~gone~~"));
        QTextDocument* doc = b.doc.get();
        QVERIFY(!doc->toPlainText().contains(QLatin1Char('*')));
        QVERIFY(formatAt(doc, "bold").fontWeight() >= QFont::Bold);
        QVERIFY(formatAt(doc, "italic").fontItalic());
        QVERIFY(formatAt(doc, "gone").fontStrikeOut());
        QVERIFY(formatAt(doc, "Title").fontPointSize() > style().font.pointSizeF());
    }

    void rawHtmlStaysText() {
        const auto b = build(QStringLiteral("<b>not bold</b> <img src=x>"));
        QVERIFY(b.doc->toPlainText().contains(QStringLiteral("<b>not bold</b>")));
        QVERIFY(formatAt(b.doc.get(), "not bold").fontWeight() < QFont::Bold);
    }

    void imagesBecomeLinksAndLoadNothing() {
        const auto b = build(QStringLiteral("look ![a cat](/etc/hosts)"));
        for (QTextBlock blk = b.doc->begin(); blk.isValid(); blk = blk.next())
            for (auto it = blk.begin(); !it.atEnd(); ++it)
                QVERIFY2(!it.fragment().charFormat().isImageFormat(), "an image survived");
        QVERIFY(b.doc->toPlainText().contains(QStringLiteral("[a cat]")));
        QCOMPARE(formatAt(b.doc.get(), "a cat").anchorHref(), QStringLiteral("/etc/hosts"));
    }

    void mentionsAreNamedButNotInsideCode() {
        const auto b = build(QStringLiteral("hi <@11> and `<@11>`"));
        const QString text = b.doc->toPlainText();
        QVERIFY(text.startsWith(QStringLiteral("hi @alice and <@11>")));
        QCOMPARE(formatAt(b.doc.get(), "@alice").fontWeight(), int(QFont::DemiBold));
    }

    void everyoneIsOnlyAMentionWhenAllowed() {
        QVERIFY(formatAt(build(QStringLiteral("<@everyone> hi"), false).doc.get(), "@everyone").fontWeight() < QFont::DemiBold);
        QCOMPARE(formatAt(build(QStringLiteral("<@everyone> hi"), true).doc.get(), "@everyone").fontWeight(), int(QFont::DemiBold));
    }

    void spoilersAreRecordedWithoutTheirPipes() {
        const auto b = build(QStringLiteral("a ||secret|| b `||code||`"));
        QVERIFY(b.doc->toPlainText().startsWith(QStringLiteral("a secret b ||code||")));
        QCOMPARE(b.spoilers.size(), 1);
        QCOMPARE(b.doc->toPlainText().mid(b.spoilers[0].start, b.spoilers[0].end - b.spoilers[0].start),
                 QStringLiteral("secret"));
    }

    void tasksCountOnlyListItems() {
        // The importer carries the checkbox past the list; neither of the
        // blocks after it is a task.
        const auto b = build(QStringLiteral("- [ ] one\n- [x] two\n\n```\ncode\n```\n\nafter"));
        QCOMPARE(b.tasks, 2);
    }

    void aClickOnTheBoxFindsTheTask() {
        const auto b = build(QStringLiteral("- [ ] one\n- [x] two"));
        QTextBlock second = b.doc->begin().next();
        QVERIFY(second.textList());
        const QRectF r = b.doc->documentLayout()->blockBoundingRect(second);
        const QTextLine line = second.layout()->lineAt(0);
        const QPointF onBox(r.left() + line.x() - line.height() / 2 - 3, r.top() + line.height() / 2);
        const QPointF onText(r.left() + line.x() + 20, r.top() + line.height() / 2);
        QCOMPARE(MessageDocument::taskAt(b, onBox), 1);
        QCOMPARE(MessageDocument::taskAt(b, onText), -1);
    }

    void lineBreaksAreKept() {
        const auto b = build(QStringLiteral("one\ntwo"));
        QVERIFY(b.doc->toPlainText().contains(QStringLiteral("one")));
        QVERIFY(!b.doc->toPlainText().contains(QStringLiteral("one two")));
    }

    void tablesRenderWithABoldHeader() {
        const auto b = build(QStringLiteral("| a | b |\n|---|---|\n| 1 | 2 |"));
        QTextTable* table = nullptr;
        for (QTextFrame* f : b.doc->rootFrame()->childFrames())
            if ((table = qobject_cast<QTextTable*>(f))) break;
        QVERIFY(table);
        QCOMPARE(table->columns(), 2);
        QVERIFY(table->cellAt(0, 0).firstCursorPosition().block().charFormat().fontWeight() >= QFont::Bold
                || formatAt(b.doc.get(), "a").fontWeight() >= QFont::Bold);
    }

    void aMaskedLinkShowsWhatItSaysAndWhereItGoes() {
        const auto b = build(QStringLiteral("[your bank](https://evil.example)"));
        const QTextBlock blk = b.doc->begin();
        const QRectF r = b.doc->documentLayout()->blockBoundingRect(blk);
        const auto link = MessageDocument::linkAt(b, QPointF(r.left() + 5, r.top() + 5));
        QCOMPARE(link.href, QStringLiteral("https://evil.example"));
        QCOMPARE(link.text, QStringLiteral("your bank"));
    }

    void excerptsHaveNoSyntaxAndHideSpoilers() {
        QCOMPARE(MessageDocument::plainExcerpt(QStringLiteral("<reply:1>**bold** <@11>\n||secret||"), nameFor, 0),
                 QStringLiteral("bold @alice ") + QString(4, QChar(0x2588)));
    }
};

static const int kOffscreen = (qputenv("QT_QPA_PLATFORM", "offscreen"), 0);
QTEST_MAIN(TestMessageDocument)
#include "tst_messagedocument.moc"
