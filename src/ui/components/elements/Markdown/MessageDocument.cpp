#include "MessageDocument.h"

#include "src/ui/components/elements/EmojiPicker/EmojiTextUtils.h"
#include "src/utils/MessageMarkup.h"

#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFrame>
#include <QTextLayout>
#include <QTextList>
#include <QTextTable>

namespace MessageMarkup = synapsys::utils::MessageMarkup;

namespace MessageDocument {

namespace {

    /**
     * @class SafeDocument
     * @brief A text document that never loads a resource.
     *
     * Images are replaced before layout anyway; this is the backstop, so a
     * path that slipped through still cannot make the reader's client open it.
     */
    class SafeDocument : public QTextDocument {
    protected:
        QVariant loadResource(int, const QUrl&) override { return {}; }
    };

    constexpr auto kFeatures = QTextDocument::MarkdownFeatures(
        QTextDocument::MarkdownDialectGitHub | QTextDocument::MarkdownNoHTML);

    std::unique_ptr<QTextDocument> makeDocument(const Style& style, int width) {
        auto doc = std::make_unique<SafeDocument>();
        doc->setDefaultFont(style.font);
        doc->setDocumentMargin(0);
        doc->setIndentWidth(20);
        QTextOption opt = doc->defaultTextOption();
        opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        doc->setDefaultTextOption(opt);
        doc->setTextWidth(std::max(1, width));
        return doc;
    }

    bool isCode(const QTextCharFormat& f) { return f.fontFixedPitch(); }

    bool isCodeBlock(const QTextBlock& b) {
        return b.blockFormat().hasProperty(QTextFormat::BlockCodeFence) || b.blockFormat().nonBreakableLines();
    }

    /** @brief Whether a position in the document is inside code, where markup stays literal. */
    bool codeAt(QTextDocument* doc, int pos) {
        QTextCursor c(doc);
        c.setPosition(pos + 1);
        return isCode(c.charFormat());
    }

    // An image becomes its address, as a link: visible for what it is, and
    // only opened if someone clicks it.
    struct Span { int pos; int len; QTextCharFormat format; };

    /** @brief Every fragment a test picks, collected first: changing the text while walking it is unsafe. */
    template <typename Pick>
    QVector<Span> fragments(QTextDocument* doc, Pick&& pick) {
        QVector<Span> out;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next())
            for (auto it = b.begin(); !it.atEnd(); ++it) {
                const QTextFragment f = it.fragment();
                QTextCharFormat cf = f.charFormat();
                if (pick(b, cf)) out.append({ f.position(), f.length(), cf });
            }
        return out;
    }

    void replaceImages(QTextDocument* doc, const Style& style) {
        const auto images = fragments(doc, [](const QTextBlock&, QTextCharFormat& cf) { return cf.isImageFormat(); });

        // Back to front, so each replacement leaves the earlier positions valid.
        for (int i = images.size() - 1; i >= 0; --i) {
            const QString url = images[i].format.toImageFormat().name();
            const QString alt = images[i].format.stringProperty(QTextFormat::ImageAltText);
            QTextCharFormat link;
            link.setAnchor(true);
            link.setAnchorHref(url);
            link.setForeground(style.link);
            link.setFontUnderline(true);

            QTextCursor c(doc);
            c.setPosition(images[i].pos);
            c.setPosition(images[i].pos + images[i].len, QTextCursor::KeepAnchor);
            c.insertText(QStringLiteral("[") + (alt.isEmpty() ? url : alt) + QStringLiteral("]"), link);
        }
    }

    void styleBlocks(QTextDocument* doc, const Style& style) {
        static const qreal kHeadingScale[] = { 1.0, 1.45, 1.3, 1.15, 1.05, 1.0, 1.0 };

        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            QTextCursor c(b);
            const QTextBlockFormat bf = b.blockFormat();

            if (const int level = bf.headingLevel(); level > 0 && level <= 6) {
                QTextCharFormat heading;
                heading.setFontPointSize(style.font.pointSizeF() * kHeadingScale[level]);
                heading.setFontWeight(QFont::Bold);
                heading.clearProperty(QTextFormat::FontSizeAdjustment);
                QTextCursor whole(b);
                whole.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
                whole.mergeCharFormat(heading);
            }

            // Quotes are indented by their bar, not by the importer's wide margin.
            if (const int quote = bf.intProperty(QTextFormat::BlockQuoteLevel); quote > 0) {
                QTextBlockFormat q = bf;
                q.setLeftMargin(12 * quote);
                q.setIndent(0);
                c.setBlockFormat(q);
            }

            if (isCodeBlock(b)) {
                QTextBlockFormat code = bf;
                code.setBackground(style.codeBackground);
                code.setLeftMargin(6);
                code.setRightMargin(6);
                c.setBlockFormat(code);
            }

        }

        // Links in the theme's colour, inline code on a tinted background.
        const auto spans = fragments(doc, [&style](const QTextBlock& b, QTextCharFormat& cf) {
            bool touched = false;
            if (cf.isAnchor()) {
                cf.setForeground(style.link);
                cf.setFontUnderline(true);
                touched = true;
            }
            if (isCode(cf) && !isCodeBlock(b)) {
                cf.setBackground(style.codeBackground);
                touched = true;
            }
            return touched;
        });
        for (const Span& s : spans) {
            QTextCursor fc(doc);
            fc.setPosition(s.pos);
            fc.setPosition(s.pos + s.len, QTextCursor::KeepAnchor);
            fc.setCharFormat(s.format);
        }

        // Tables: thin rules, some padding, and a header row that is bold
        // all the way across, which the importer only half does.
        for (QTextFrame* frame : doc->rootFrame()->childFrames()) {
            auto* table = qobject_cast<QTextTable*>(frame);
            if (!table) continue;
            QTextTableFormat tf = table->format();
            tf.setBorder(1);
            tf.setBorderBrush(style.rule);
            tf.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
            tf.setBorderCollapse(true);
            tf.setCellPadding(4);
            tf.setCellSpacing(0);
            table->setFormat(tf);

            QTextCharFormat bold;
            bold.setFontWeight(QFont::Bold);
            for (int col = 0; col < table->columns(); ++col) {
                QTextTableCell cell = table->cellAt(0, col);
                QTextCursor cc = cell.firstCursorPosition();
                cc.setPosition(cell.lastCursorPosition().position(), QTextCursor::KeepAnchor);
                cc.mergeCharFormat(bold);
            }
        }
    }

    // Mentions are literal "<@id>" text after import; each becomes "@name",
    // styled, unless it sits in code, where it stays exactly as typed.
    void styleMentions(QTextDocument* doc, const NameForId& nameForId, bool allowEveryone, const Style& style) {
        static const QRegularExpression token(QStringLiteral("<@([0-9]{1,20}|everyone|here)>"));

        QTextCharFormat mention;
        QColor wash = style.mention;
        wash.setAlpha(80);
        mention.setForeground(style.mentionText);
        mention.setBackground(wash);
        mention.setFontWeight(QFont::DemiBold);

        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            int from = 0;
            while (true) {
                const QRegularExpressionMatch m = token.match(b.text(), from);
                if (!m.hasMatch()) break;
                const int pos = b.position() + m.capturedStart(0);
                from = m.capturedEnd(0);
                if (codeAt(doc, pos)) continue;

                const QString target = m.captured(1);
                const bool broadcast = target == QLatin1String("everyone") || target == QLatin1String("here");
                const QString shown = QLatin1Char('@') + (broadcast ? target : (nameForId ? nameForId(target.toULongLong()) : target));

                QTextCursor c(doc);
                c.setPosition(pos);
                c.setPosition(pos + m.capturedLength(0), QTextCursor::KeepAnchor);
                QTextCharFormat f = c.charFormat();
                if (!broadcast || allowEveryone) f.merge(mention);
                c.insertText(shown, f);
                from = m.capturedStart(0) + shown.size();
            }
        }
    }

    // ||text|| on one line, outside code. The pipes go; the text is recorded
    // so paint() can cover it until it is clicked.
    QVector<Spoiler> extractSpoilers(QTextDocument* doc) {
        static const QRegularExpression pair(QStringLiteral("\\|\\|(.+?)\\|\\|"));
        QVector<Spoiler> spoilers;

        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            int from = 0;
            while (true) {
                const QRegularExpressionMatch m = pair.match(b.text(), from);
                if (!m.hasMatch()) break;
                const int start = b.position() + m.capturedStart(0);
                from = m.capturedEnd(0);
                if (codeAt(doc, start)) continue;

                QTextCursor c(doc);
                c.setPosition(b.position() + m.capturedEnd(0) - 2);
                c.setPosition(b.position() + m.capturedEnd(0), QTextCursor::KeepAnchor);
                c.removeSelectedText();
                c.setPosition(start);
                c.setPosition(start + 2, QTextCursor::KeepAnchor);
                c.removeSelectedText();

                spoilers.append({ start, start + static_cast<int>(m.captured(1).size()) });
                from = m.capturedStart(0) + m.captured(1).size();
            }
        }
        return spoilers;
    }

    void enlargeEmoji(QTextDocument* doc, const Style& style) {
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            const auto ranges = EmojiTextUtils::emojiFormatRanges(b.text(), style.font, 1.35, style.emojiPointSize);
            for (const auto& r : ranges) {
                QTextCursor c(doc);
                c.setPosition(b.position() + r.start);
                c.setPosition(b.position() + r.start + r.length, QTextCursor::KeepAnchor);
                c.mergeCharFormat(r.format);
            }
        }
    }

    int countTasks(QTextDocument* doc) {
        int n = 0;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            // The importer carries a checkbox state past the end of its list;
            // only a block that is a list item is really a task.
            const auto marker = b.blockFormat().marker();
            if (b.textList() && marker != QTextBlockFormat::MarkerType::NoMarker) ++n;
        }
        return n;
    }

    /** @brief The on-screen rectangles a range of characters covers. */
    QVector<QRectF> rectsFor(QTextDocument* doc, int start, int end) {
        QVector<QRectF> rects;
        for (QTextBlock b = doc->findBlock(start); b.isValid() && b.position() < end; b = b.next()) {
            QTextLayout* layout = b.layout();
            const QPointF origin = doc->documentLayout()->blockBoundingRect(b).topLeft();
            for (int i = 0; i < layout->lineCount(); ++i) {
                const QTextLine line = layout->lineAt(i);
                const int lineStart = b.position() + line.textStart();
                const int lineEnd   = lineStart + line.textLength();
                const int s = std::max(start, lineStart), e = std::min(end, lineEnd);
                if (s >= e) continue;
                const qreal x1 = line.cursorToX(s - b.position());
                const qreal x2 = line.cursorToX(e - b.position());
                rects.append(QRectF(origin.x() + std::min(x1, x2), origin.y() + line.y(),
                                    std::abs(x2 - x1), line.height()));
            }
        }
        return rects;
    }
}

Built build(const QString& body, const NameForId& nameForId, bool allowEveryone, const Style& style, int width) {
    Built built;
    built.doc = makeDocument(style, width);
    built.doc->setMarkdown(MessageMarkup::withHardLineBreaks(body), kFeatures);

    replaceImages(built.doc.get(), style);
    styleBlocks(built.doc.get(), style);
    styleMentions(built.doc.get(), nameForId, allowEveryone, style);
    built.spoilers = extractSpoilers(built.doc.get());
    enlargeEmoji(built.doc.get(), style);
    built.tasks = countTasks(built.doc.get());

    built.doc->setTextWidth(std::max(1, width));
    return built;
}

Built buildPlain(const QString& text, const Style& style, int width) {
    Built built;
    built.doc = makeDocument(style, width);
    built.doc->setPlainText(text);
    enlargeEmoji(built.doc.get(), style);
    return built;
}

void paint(QPainter* painter, const Built& built, const QPointF& topLeft, const Style& style, const QSet<int>& revealed) {
    if (!built.doc) return;
    painter->save();
    painter->translate(topLeft);

    // A quote is drawn indented; the bar down its left edge is drawn here.
    for (QTextBlock b = built.doc->begin(); b.isValid(); b = b.next()) {
        if (b.blockFormat().intProperty(QTextFormat::BlockQuoteLevel) <= 0) continue;
        const QRectF r = built.doc->documentLayout()->blockBoundingRect(b);
        painter->fillRect(QRectF(0, r.top(), 3, r.height()), style.rule);
    }

    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, style.text);
    ctx.palette.setColor(QPalette::Link, style.link);
    built.doc->documentLayout()->draw(painter, ctx);

    // Covered, not recoloured: colour emoji ignore the text colour, so a
    // recoloured spoiler would still show them.
    painter->setRenderHint(QPainter::Antialiasing, true);
    for (int i = 0; i < built.spoilers.size(); ++i) {
        const auto rects = rectsFor(built.doc.get(), built.spoilers[i].start, built.spoilers[i].end);
        for (const QRectF& r : rects) {
            if (revealed.contains(i)) {
                QColor faint = style.spoiler;
                faint.setAlpha(60);
                painter->fillRect(r, faint);
            } else {
                painter->setPen(Qt::NoPen);
                painter->setBrush(style.spoiler);
                painter->drawRoundedRect(r.adjusted(-1, 0, 1, 0), 3, 3);
            }
        }
    }
    painter->restore();
}

Link linkAt(const Built& built, const QPointF& pos) {
    Link link;
    if (!built.doc) return link;
    link.href = built.doc->documentLayout()->anchorAt(pos);
    if (link.href.isEmpty()) return link;

    // The whole run of text carrying that address, so a masked link can be told apart.
    const int hit = built.doc->documentLayout()->hitTest(pos, Qt::FuzzyHit);
    const QTextBlock b = built.doc->findBlock(hit);
    for (auto it = b.begin(); !it.atEnd(); ++it) {
        const QTextFragment f = it.fragment();
        if (f.charFormat().anchorHref() == link.href) link.text += f.text();
    }
    return link;
}

int spoilerAt(const Built& built, const QPointF& pos) {
    if (!built.doc) return -1;
    for (int i = 0; i < built.spoilers.size(); ++i)
        for (const QRectF& r : rectsFor(built.doc.get(), built.spoilers[i].start, built.spoilers[i].end))
            if (r.adjusted(-2, -1, 2, 1).contains(pos)) return i;
    return -1;
}

int taskAt(const Built& built, const QPointF& pos) {
    if (!built.doc) return -1;
    int n = 0;
    for (QTextBlock b = built.doc->begin(); b.isValid(); b = b.next()) {
        if (!b.textList() || b.blockFormat().marker() == QTextBlockFormat::MarkerType::NoMarker) continue;

        // The checkbox is drawn in the indent, left of where the text starts,
        // on the first line of the item.
        const QRectF r = built.doc->documentLayout()->blockBoundingRect(b);
        const QTextLine first = b.layout()->lineAt(0);
        const qreal textLeft = r.left() + first.x();
        const QRectF box(textLeft - first.height() - 6, r.top() + first.y(), first.height() + 6, first.height());
        if (box.contains(pos)) return n;
        ++n;
    }
    return -1;
}

QString plainExcerpt(const QString& text, const NameForId& nameForId, int maxChars) {
    // Laid out only to strip the syntax; its fonts never matter.
    SafeDocument doc;
    doc.setMarkdown(MessageMarkup::withHardLineBreaks(MessageMarkup::body(text)), kFeatures);
    QString plain = doc.toPlainText();
    plain.remove(QChar::ObjectReplacementCharacter);

    static const QRegularExpression spoiler(QStringLiteral("\\|\\|(.+?)\\|\\|"));
    plain.replace(spoiler, QStringLiteral("████"));
    plain = MessageMarkup::render(plain, nameForId).text.simplified();

    if (maxChars > 0 && plain.size() > maxChars)
        plain = plain.left(maxChars).trimmed() + QChar(0x2026);
    return plain;
}

}
