#include <QtTest>
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QTextBlock>
#include <QTextFrame>
#include <QTextList>
#include <QTextTable>

#include "src/ui/chat/markdown/MessageDocument.h"

class TestMessageDocument : public QObject {
    Q_OBJECT

    MessageDocument::Style style() const {
        MessageDocument::Style s;
        s.font = QFont(QStringLiteral("Sans"), 11);
        s.text = Qt::white; s.link = Qt::cyan; s.mention = Qt::red; s.mentionText = Qt::white;
        s.codeBackground = Qt::darkGray; s.rule = Qt::gray; s.spoiler = Qt::black;
        return s;
    }

    static QString nameFor(quint64 id) { return id == 11 ? QStringLiteral("alice") : id == 12 ? QStringLiteral("robin@workbench") : QStringLiteral("unknown"); }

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

    void mentionsArePillsOneEach() {
        const auto b = build(QStringLiteral("hi <@11><@11> and <@everyone>"), true);
        const QString text = b.doc->toPlainText();

        QCOMPARE(b.mentions.size(), 3);
        QCOMPARE(text.mid(b.mentions[0].start, b.mentions[0].end - b.mentions[0].start), QStringLiteral("@alice"));
        QCOMPARE(text.mid(b.mentions[1].start, b.mentions[1].end - b.mentions[1].start), QStringLiteral("@alice"));
        QCOMPARE(text.mid(b.mentions[2].start, b.mentions[2].end - b.mentions[2].start), QStringLiteral("@everyone"));

        // No flat wash behind them any more; the pill is painted instead.
        QCOMPARE(formatAt(b.doc.get(), "@alice").background().style(), Qt::NoBrush);
        // Somebody not allowed to ping everyone gets no pill for it.
        QCOMPARE(build(QStringLiteral("<@everyone>"), false).mentions.size(), 0);
        // Someone on a linked server, shown as name@server: one pill, not two.
        const auto remote = build(QStringLiteral("thanks <@12><@11>"));
        QCOMPARE(remote.mentions.size(), 2);
        QCOMPARE(remote.doc->toPlainText().mid(remote.mentions[0].start, remote.mentions[0].end - remote.mentions[0].start), QStringLiteral("@robin@workbench"));
    }

    void anotherServersPersonHasTheirBadgeInThePill() {
        const QHash<quint64, synapsys::ui::ServerFace> servers{ { 12, { QStringLiteral("workbench"), {}, {}, {} } } };
        const auto b = MessageDocument::build(QStringLiteral("thanks <@12> and <@11>"), [](quint64 id) { return id == 12 ? QStringLiteral("Robin") : QStringLiteral("alice"); },
                                              false, style(), 400, {}, {}, servers);
        QCOMPARE(b.mentions.size(), 2);
        // The name, then room for the badge (a thin and an em space), all one pill; the badge kept by the pill's start.
        QCOMPARE(b.doc->toPlainText().mid(b.mentions[0].start, b.mentions[0].end - b.mentions[0].start), QStringLiteral("@Robin\u2009\u2003"));
        QCOMPARE(b.mentionServers.size(), 1);
        QCOMPARE(b.mentionServers.value(b.mentions[0].start).name, QStringLiteral("workbench"));
        QVERIFY(!b.mentionServers.contains(b.mentions[1].start));
        if (qEnvironmentVariableIsSet("SHOTS")) {
            QImage img(420, 40, QImage::Format_ARGB32_Premultiplied);
            img.fill(QColor(0x1e, 0x1f, 0x24));
            QPainter p(&img);
            MessageDocument::paint(&p, b, QPointF(4, 4), style(), {});
            p.end();
            img.save(qEnvironmentVariable("SHOTS") + QStringLiteral("/pill-badge.png"));
        }
    }

    void aRolePingsOnlyWhereTheServerSaidSo() {
        MessageDocument::Roles roles;
        roles.name = [](quint64 id) { return id == 4 ? QStringLiteral("Moderator") : QStringLiteral("Crew"); };
        roles.colour = [](quint64 id) { return id == 4 ? QColor(0x3b, 0xa5, 0x5d) : QColor(); };
        roles.pinging = { 4 };

        const auto b = MessageDocument::build(QStringLiteral("hey <@&4> and <@&5>, not `<@&4>`"), nameFor, false, style(), 400, {}, roles);
        QVERIFY(b.doc->toPlainText().startsWith(QStringLiteral("hey @Moderator and @Crew, not <@&4>")));

        // The stamped one is a pill in its own colour; the other is a plain word.
        QCOMPARE(b.mentions.size(), 1);
        QCOMPARE(b.mentionColours.value(b.mentions[0].start), QColor(0x3b, 0xa5, 0x5d));
        QCOMPARE(formatAt(b.doc.get(), "@Moderator").foreground().color(), QColor(0x3b, 0xa5, 0x5d));
        QCOMPARE(MessageDocument::plainExcerpt(QStringLiteral("ping <@&4>"), nameFor, 0, {}, roles.name), QStringLiteral("ping @Moderator"));
    }

    void aChannelIsALinkByItsCurrentName() {
        const auto nameForChannel = [](quint64 id) { return id == 7 ? QStringLiteral("Off Topic") : QString(); };
        const auto b = MessageDocument::build(QStringLiteral("look in <#7> or `<#7>`"), nameFor, false, style(), 400, nameForChannel);
        const QString text = b.doc->toPlainText();

        QVERIFY(text.startsWith(QStringLiteral("look in #Off Topic or <#7>")));
        QCOMPARE(b.mentions.size(), 1);
        QCOMPARE(formatAt(b.doc.get(), "#Off Topic").anchorHref(), QStringLiteral("synapsys-channel:7"));
        QCOMPARE(MessageDocument::plainExcerpt(QStringLiteral("see <#7>"), nameFor, 0, nameForChannel), QStringLiteral("see #Off Topic"));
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

    void aSpoilerAfterACustomEmojiCoversItsOwnText() {
        // The emoji's placeholder is longer than the one character it
        // becomes: recorded before it collapsed, the spoiler would sit past
        // the secret and leave it in the open.
        MessageDocument::setCustomEmoji({ [](quint64 id) { return id == 5; }, {} });
        const auto b = build(QStringLiteral("<emoji:5:party> <emoji:5:party> ||secret|| after"));
        MessageDocument::setCustomEmoji({});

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

    void alertsBecomeTitledRuns() {
        const auto b = build(QStringLiteral("> [!WARNING]\n> careful now\n\nafter"));

        QCOMPARE(b.alerts.size(), 1);
        QVERIFY(b.alerts[0].alert == MessageDocument::Alert::Warning);
        QCOMPARE(b.alerts[0].last - b.alerts[0].first, 1);
        QVERIFY(!b.doc->toPlainText().contains(QStringLiteral("[!WARNING]")));
        QVERIFY(b.doc->toPlainText().startsWith(QStringLiteral("label.alertWarning")));
    }

    void severalAlertsInOneMessageAreSeparate() {
        const auto b = build(QStringLiteral("> [!NOTE]\n> a\n\n> [!TIP]\n> b\n\n> plain"));

        QCOMPARE(b.alerts.size(), 2);
        QVERIFY(b.alerts[0].alert == MessageDocument::Alert::Note);
        QVERIFY(b.alerts[1].alert == MessageDocument::Alert::Tip);
        QCOMPARE(b.alerts[1].last - b.alerts[1].first, 1);
        QVERIFY(!b.doc->toPlainText().contains(QStringLiteral("[!TIP]")));
    }

    void onlyAWholeFirstLineMakesAnAlert() {
        QVERIFY(build(QStringLiteral("> just a quote")).alerts.isEmpty());
        QVERIFY(build(QStringLiteral("> [!NOTE] with text after")).alerts.isEmpty());
        QVERIFY(build(QStringLiteral("> first\n> [!NOTE]")).alerts.isEmpty());
        QVERIFY(build(QStringLiteral("[!NOTE] not quoted")).alerts.isEmpty());
        QCOMPARE(build(QStringLiteral("> [!tip]\n> lower case works")).alerts.size(), 1);
    }

    void codeBlocksAreRunsAndColoured() {
        const auto b = build(QStringLiteral("```cpp\nint x = 1;\n// note\n```\n\n```\nint plain;\n```"));
        QCOMPARE(b.codeBlocks.size(), 2);
        QCOMPARE(b.codeBlocks[0].last - b.codeBlocks[0].first, 1);

        const QColor typeColour = formatAt(b.doc.get(), "int x").foreground().color();
        QVERIFY2(typeColour.isValid() && typeColour != style().text, "cpp was not coloured");
        QVERIFY(formatAt(b.doc.get(), "note").fontItalic());
        QVERIFY(formatAt(b.doc.get(), "plain").foreground().style() == Qt::NoBrush
                || formatAt(b.doc.get(), "plain").foreground().color() != typeColour);
        QVERIFY(formatAt(b.doc.get(), "int x").fontPointSize() < style().font.pointSizeF());
    }

    void markupInsideACodeBlockStaysLiteral() {
        const auto b = build(QStringLiteral("```\nping <@11> ||x||\n```"));
        QVERIFY(b.doc->toPlainText().contains(QStringLiteral("ping <@11> ||x||")));
        QVERIFY(b.spoilers.isEmpty());
    }

    void inlineCodeIsAPillInASmallerFont() {
        const auto b = build(QStringLiteral("run `make install` now"));

        QCOMPARE(b.inlineCode.size(), 1);
        QCOMPARE(b.doc->toPlainText().mid(b.inlineCode[0].start, b.inlineCode[0].end - b.inlineCode[0].start),
                 QStringLiteral("make install"));
        QVERIFY(formatAt(b.doc.get(), "make").fontPointSize() < style().font.pointSizeF());
        QCOMPARE(formatAt(b.doc.get(), "make").background().style(), Qt::NoBrush);
    }

    void anAlertExcerptReadsAsItsTitle() {
        QCOMPARE(MessageDocument::plainExcerpt(QStringLiteral("> [!TIP]\n> drink water"), nameFor, 0),
                 QStringLiteral("label.alertTip: drink water"));
    }

    void excerptsHaveNoSyntaxAndHideSpoilers() {
        QCOMPARE(MessageDocument::plainExcerpt(QStringLiteral("<reply:1>**bold** <@11>\n||secret||"), nameFor, 0),
                 QStringLiteral("bold @alice ") + QString(4, QChar(0x2588)));
    }

    void anImageOnlyExcerptSaysHowManyImages() {
        const QString img = QStringLiteral("<img:0123456789abcdef0123456789abcdef:%1:png:10x20:300:x.png>")
                                .arg(QString(43, QLatin1Char('A')));
        QCOMPARE(MessageDocument::plainExcerpt(img, nameFor, 0), QStringLiteral("label.oneImage"));
        QCOMPARE(MessageDocument::plainExcerpt(QStringLiteral("<reply:5>") + img + img, nameFor, 0), QStringLiteral("label.manyImages"));
        QCOMPARE(MessageDocument::plainExcerpt(img + QStringLiteral("look"), nameFor, 0), QStringLiteral("look"));
    }

    // --- Math ---

    static int objects(QTextDocument* doc) { return doc->toPlainText().count(QChar::ObjectReplacementCharacter); }

    void aMathBlockBecomesOneFormula() {
        const auto b = build(QStringLiteral("before\n\n```math\n\\frac{a}{b}\n+ c\n```\n\nafter"));

        QCOMPARE(objects(b.doc.get()), 1);
        QVERIFY(b.codeBlocks.isEmpty());             // drawn, not boxed as code
        QVERIFY(!b.doc->toPlainText().contains(QLatin1String("frac")));

        // At the left edge, like the rest of the message.
        const QTextBlock math = b.doc->findBlock(b.doc->toPlainText().indexOf(QChar::ObjectReplacementCharacter));
        QVERIFY(!(math.blockFormat().alignment() & Qt::AlignHCenter));
    }

    void aMathBlockThatIsRefusedStaysCode() {
        const auto b = build(QStringLiteral("```math\n\\newcommand{\\x}{\\x}\\x\n```"));
        QCOMPARE(objects(b.doc.get()), 0);
        QCOMPARE(b.codeBlocks.size(), 1);
        QVERIFY(b.doc->toPlainText().contains(QLatin1String("newcommand")));
    }

    void aMathBlockWithAnUnboundedSpanStaysCode() {
        const auto b = build(QStringLiteral("```math\n\\begin{array}{c}\\multicolumn{99999999}{c}{x}\\end{array}\n```"));
        QCOMPARE(objects(b.doc.get()), 0);
        QCOMPARE(b.codeBlocks.size(), 1);

        const auto r = build(QStringLiteral("count $`\\Roman{999999999}`$ here"));
        QCOMPARE(objects(r.doc.get()), 0);
        QCOMPARE(r.inlineCode.size(), 1);
    }

    void inlineMathSitsInTheLine() {
        const auto b = build(QStringLiteral("area $`\\pi r^2`$ here, but `code` and $5 stay"));

        QCOMPARE(objects(b.doc.get()), 1);
        QVERIFY(!b.doc->toPlainText().contains(QLatin1String("\\pi")));
        QCOMPARE(b.inlineCode.size(), 1);            // only the real code is a pill
        QVERIFY(b.doc->toPlainText().contains(QLatin1String("$5 stay")));
        QVERIFY(b.doc->toPlainText().startsWith(QLatin1String("area ")));
    }

    void brokenInlineMathStaysCode() {
        const auto b = build(QStringLiteral("$`\\frac{1}{`$"));
        QCOMPARE(objects(b.doc.get()), 0);
        QCOMPARE(b.inlineCode.size(), 1);
    }

    void aMessageSetsOnlyTheFirstFormulas() {
        // Far more than one message may set: the first ones are drawn, the rest stay as the code they were.
        QString text;
        for (int i = 0; i < 200; ++i) text += QStringLiteral("$`x^%1`$ ").arg(i + 1);
        const auto b = build(text);

        QCOMPARE(objects(b.doc.get()), 64);
        QVERIFY(!b.doc->toPlainText().contains(QLatin1String("x^64$")));
        QVERIFY(b.doc->toPlainText().contains(QLatin1String("x^65$")));
        QVERIFY(b.doc->toPlainText().contains(QLatin1String("x^200$")));
    }

    void anOtherLanguagesBlockIsNotMath() {
        const auto b = build(QStringLiteral("```latex\n\\frac{a}{b}\n```"));
        QCOMPARE(objects(b.doc.get()), 0);
        QCOMPARE(b.codeBlocks.size(), 1);
    }
};

static const int kOffscreen = (qputenv("QT_QPA_PLATFORM", "offscreen"), 0);
QTEST_MAIN(TestMessageDocument)
#include "tst_messagedocument.moc"
