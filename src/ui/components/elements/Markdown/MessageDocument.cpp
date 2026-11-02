#include "MessageDocument.h"

#include "src/ui/components/elements/EmojiPicker/EmojiTextUtils.h"
#include "CodeHighlighter.h"
#include "MathFormula.h"
#include "src/utils/MessageMarkup.h"
#include "src/model/Expressions.h"

#include <algorithm>
#include <QAbstractTextDocumentLayout>
#include "src/ui/components/elements/EmojiPicker/EmojiFont.h"
#include <QFontInfo>
#include <QTextBoundaryFinder>
#include <QCoreApplication>
#include <QPainterPath>
#include <QPainter>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextFrame>
#include <QTextLayout>
#include <QTextList>
#include <QTextObjectInterface>
#include <QTextTable>
#include <cmath>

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

        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPointSizeF(style.font.pointSizeF() * 0.87);
        opt.setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')) * 4);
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
        if (isCodeBlock(doc->findBlock(pos))) return true;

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

    /** @brief Room between a cell's text and its rules. */
    constexpr qreal kCellPadX = 10;
    constexpr qreal kCellPadY = 5;

    /** @brief Space above and below a table. */
    constexpr qreal kTableGap = 6;

    QVector<QTextTable*> tablesIn(QTextFrame* frame) {
        QVector<QTextTable*> tables;
        for (QTextFrame* child : frame->childFrames()) {
            if (auto* table = qobject_cast<QTextTable*>(child)) tables.append(table);
            tables += tablesIn(child);
        }
        return tables;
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

            // The box behind a code block is painted; here it only gets room,
            // and long lines wrap inside it instead of running off the edge.
            if (isCodeBlock(b)) {
                QTextBlockFormat code = bf;
                code.clearBackground();
                code.setLeftMargin(10);
                code.setRightMargin(10);
                code.setNonBreakableLines(false);
                c.setBlockFormat(code);

                // The importer gives block text its font some other way than
                // per character; set it per character, so everything that asks
                // "is this code?" gets the same answer for blocks and inline.
                QTextCharFormat mono;
                mono.setFontFixedPitch(true);
                mono.setFontFamilies({ QStringLiteral("monospace") });
                mono.setFontPointSize(style.font.pointSizeF() * 0.87);
                QTextCursor whole(b);
                whole.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
                whole.mergeCharFormat(mono);
                QTextCharFormat blockChar = b.charFormat();
                blockChar.merge(mono);
                whole.setBlockCharFormat(blockChar);
            }
        }

        // Links in the theme's colour; code a size down from the text, the
        // way it reads comfortably next to proportional type.
        const auto spans = fragments(doc, [&style](const QTextBlock&, QTextCharFormat& cf) {
            bool touched = false;
            if (cf.isAnchor()) {
                cf.setForeground(style.link);
                cf.setFontUnderline(true);
                touched = true;
            }
            if (isCode(cf)) {
                cf.setFontPointSize(style.font.pointSizeF() * 0.87);
                cf.clearBackground();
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

        // Tables get room here and their rules in paint(), where the outline
        // can be rounded; the header row is bold all the way across, which
        // the importer only half does.
        for (QTextTable* table : tablesIn(doc->rootFrame())) {
            QTextTableFormat tf = table->format();
            tf.setBorder(0);
            tf.setBorderStyle(QTextFrameFormat::BorderStyle_None);
            tf.setCellPadding(0);
            tf.setCellSpacing(0);
            tf.setPadding(0);
            tf.setTopMargin(kTableGap);
            tf.setBottomMargin(kTableGap);
            table->setFormat(tf);

            QTextCharFormat bold;
            bold.setFontWeight(QFont::Bold);
            for (int row = 0; row < table->rows(); ++row)
                for (int col = 0; col < table->columns(); ++col) {
                    QTextTableCell cell = table->cellAt(row, col);
                    QTextTableCellFormat cf = cell.format().toTableCellFormat();
                    cf.setTopPadding(kCellPadY);
                    cf.setBottomPadding(kCellPadY);
                    cf.setLeftPadding(kCellPadX);
                    cf.setRightPadding(kCellPadX);

                    // Centred, so a cell of only code, which sets a shorter
                    // line, still lines up with the rest of its row.
                    cf.setVerticalAlignment(QTextCharFormat::AlignMiddle);
                    cell.setFormat(cf);

                    if (row > 0) continue;
                    QTextCursor cc = cell.firstCursorPosition();
                    cc.setPosition(cell.lastCursorPosition().position(), QTextCursor::KeepAnchor);
                    cc.mergeCharFormat(bold);
                }
        }
    }

    /** @brief How far a code box reaches beyond its text, above and below. */
    constexpr qreal kCodePad = 8;

    /** @brief The margin that reserves it, plus a gap to what is outside. */
    constexpr qreal kCodeMargin = 14;

    /** @brief Room either side of inline code, so its pill does not touch the text. */
    constexpr qreal kInlinePad = 5;

    /** @brief Runs of consecutive code blocks that share a language. */
    QVector<BlockRun> codeRuns(QTextDocument* doc) {
        QVector<BlockRun> runs;
        QString language;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            if (!isCodeBlock(b)) continue;

            const QString lang = b.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage);
            const QTextBlock prev = b.previous();
            if (!runs.isEmpty() && prev.isValid() && isCodeBlock(prev) && prev.blockNumber() == runs.last().last
                && lang == language) {
                runs.last().last = b.blockNumber();
            } else {
                runs.append({ b.blockNumber(), b.blockNumber(), Alert::Note });
                language = lang;
            }
        }
        return runs;
    }

    void padCodeRuns(QTextDocument* doc, const QVector<BlockRun>& runs) {
        // A margin on the document's first or last block does not count, so a
        // box there would reach past the document into the row's header.
        if (!runs.isEmpty()) {
            QTextFrameFormat frame = doc->rootFrame()->frameFormat();
            if (runs.first().first == 0) frame.setTopMargin(kCodePad);
            if (runs.last().last == doc->blockCount() - 1) frame.setBottomMargin(kCodePad);
            doc->rootFrame()->setFrameFormat(frame);
        }

        for (const BlockRun& run : runs) {
            QTextBlock first = doc->findBlockByNumber(run.first);
            // Margins sit outside the block's rectangle, and neighbours'
            // margins collapse; the box is drawn kCodePad beyond the text,
            // so this leaves that as padding and the rest as a gap outside.
            QTextBlockFormat f = first.blockFormat();
            f.setTopMargin(kCodeMargin);
            QTextCursor(first).setBlockFormat(f);

            QTextBlock last = doc->findBlockByNumber(run.last);
            QTextBlockFormat l = last.blockFormat();
            l.setBottomMargin(kCodeMargin);
            QTextCursor(last).setBlockFormat(l);
        }
    }

    QColor tokenColour(CodeHighlighter::Kind kind, bool dark) {
        using K = CodeHighlighter::Kind;
        // GitHub's own colours, dark and light.
        switch (kind) {
            case K::Keyword:
            case K::Preprocessor: return dark ? QColor(0xff, 0x7b, 0x72) : QColor(0xcf, 0x22, 0x2e);
            case K::Type:         return dark ? QColor(0xff, 0xa6, 0x57) : QColor(0x95, 0x38, 0x00);
            case K::String:       return dark ? QColor(0xa5, 0xd6, 0xff) : QColor(0x0a, 0x30, 0x69);
            case K::Comment:      return dark ? QColor(0x8b, 0x94, 0x9e) : QColor(0x6e, 0x77, 0x81);
            case K::Number:
            case K::Literal:      return dark ? QColor(0x79, 0xc0, 0xff) : QColor(0x05, 0x50, 0xae);
            case K::Function:     return dark ? QColor(0xd2, 0xa8, 0xff) : QColor(0x82, 0x50, 0xdf);
            case K::Inserted:     return dark ? QColor(0x7e, 0xe7, 0x87) : QColor(0x11, 0x63, 0x29);
            case K::Deleted:      return dark ? QColor(0xff, 0xa1, 0x98) : QColor(0x82, 0x07, 0x1e);
        }
        return {};
    }

    void highlightCode(QTextDocument* doc, const QVector<BlockRun>& runs, const Style& style) {
        for (const BlockRun& run : runs) {
            const QTextBlock first = doc->findBlockByNumber(run.first);
            const QString language = first.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage);
            if (!CodeHighlighter::supports(language)) continue;

            // One string for the whole block, so a comment or string can span
            // lines; block separators are one position each, like the newline.
            QStringList lines;
            for (QTextBlock b = first; b.isValid() && b.blockNumber() <= run.last; b = b.next()) lines << b.text();
            const QString code = lines.join(QLatin1Char('\n'));

            for (const auto& token : CodeHighlighter::tokenize(code, language)) {
                QTextCharFormat f;
                f.setForeground(tokenColour(token.kind, style.dark));
                if (token.kind == CodeHighlighter::Kind::Comment) f.setFontItalic(true);

                QTextCursor c(doc);
                c.setPosition(first.position() + token.start);
                c.setPosition(first.position() + token.start + token.length, QTextCursor::KeepAnchor);
                c.mergeCharFormat(f);
            }
        }
    }

    QColor alertColour(Alert alert, bool dark) {
        switch (alert) {
            case Alert::Note:      return dark ? QColor(0x44, 0x93, 0xf8) : QColor(0x09, 0x69, 0xda);
            case Alert::Tip:       return dark ? QColor(0x3f, 0xb9, 0x50) : QColor(0x1a, 0x7f, 0x37);
            case Alert::Important: return dark ? QColor(0xab, 0x7d, 0xf8) : QColor(0x82, 0x50, 0xdf);
            case Alert::Warning:   return dark ? QColor(0xd2, 0x99, 0x22) : QColor(0x9a, 0x67, 0x00);
            case Alert::Caution:   return dark ? QColor(0xf8, 0x51, 0x49) : QColor(0xd1, 0x24, 0x2f);
        }
        return {};
    }

    QString alertTitle(Alert alert) {
        switch (alert) {
            case Alert::Note:      return QCoreApplication::translate("MessageDocument", "label.alertNote");
            case Alert::Tip:       return QCoreApplication::translate("MessageDocument", "label.alertTip");
            case Alert::Important: return QCoreApplication::translate("MessageDocument", "label.alertImportant");
            case Alert::Warning:   return QCoreApplication::translate("MessageDocument", "label.alertWarning");
            case Alert::Caution:   return QCoreApplication::translate("MessageDocument", "label.alertCaution");
        }
        return {};
    }

    const QRegularExpression& alertMarker() {
        static const QRegularExpression re(QStringLiteral("\\[!(NOTE|TIP|IMPORTANT|WARNING|CAUTION)\\]"),
                                           QRegularExpression::CaseInsensitiveOption);
        return re;
    }

    Alert alertFrom(const QString& word) {
        const QString w = word.toUpper();
        if (w == QLatin1String("TIP"))       return Alert::Tip;
        if (w == QLatin1String("IMPORTANT")) return Alert::Important;
        if (w == QLatin1String("WARNING"))   return Alert::Warning;
        if (w == QLatin1String("CAUTION"))   return Alert::Caution;
        return Alert::Note;
    }

    // A quote whose first line is exactly [!NOTE] (or another kind) is an
    // alert: that line becomes the title, and paint() draws its colour and icon.
    QVector<BlockRun> styleAlerts(QTextDocument* doc, const Style& style) {
        QVector<BlockRun> alerts;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            if (b.blockFormat().intProperty(QTextFormat::BlockQuoteLevel) <= 0) continue;
            const QTextBlock prev = b.previous();
            if (prev.isValid() && prev.blockFormat().intProperty(QTextFormat::BlockQuoteLevel) > 0) continue;

            const QString line = b.text().trimmed();
            const QRegularExpressionMatch m = alertMarker().match(line);
            if (!m.hasMatch() || m.capturedStart(0) != 0 || m.capturedLength(0) != line.size()) continue;

            BlockRun run{ b.blockNumber(), b.blockNumber(), alertFrom(m.captured(1)) };
            for (QTextBlock n = b.next(); n.isValid() && n.blockFormat().intProperty(QTextFormat::BlockQuoteLevel) > 0; n = n.next())
                run.last = n.blockNumber();

            QTextCharFormat title;
            title.setFontWeight(QFont::DemiBold);
            title.setForeground(alertColour(run.alert, style.dark));
            QTextCursor c(b);
            c.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            c.insertText(alertTitle(run.alert), title);

            QTextBlockFormat bf = b.blockFormat();
            bf.setTextIndent(20);   // room for the icon
            QTextCursor(b).setBlockFormat(bf);
            alerts.append(run);
        }
        return alerts;
    }

    // The zero-width paragraph that keeps two quotes apart should separate
    // them, not open a blank line between them.
    void shrinkQuoteSeparators(QTextDocument* doc) {
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            if (b.text() != QString(QChar(0x200B))) continue;

            QTextBlockFormat bf = b.blockFormat();
            bf.setTopMargin(0);
            bf.setBottomMargin(0);
            bf.setLineHeight(2, QTextBlockFormat::FixedHeight);
            QTextCursor(b).setBlockFormat(bf);
        }
    }

    /** @brief Pads a run's edges with letter spacing, so a pill drawn round it clears the text beside it. */
    void padRuns(QTextDocument* doc, const QVector<Spoiler>& runs) {
        QTextCharFormat spaced;
        spaced.setFontLetterSpacingType(QFont::AbsoluteSpacing);
        spaced.setFontLetterSpacing(kInlinePad);

        auto widen = [doc, &spaced](int pos) {
            if (pos < 0 || doc->characterAt(pos) == QChar::ParagraphSeparator) return;
            QTextCursor c(doc);
            c.setPosition(pos);
            c.setPosition(pos + 1, QTextCursor::KeepAnchor);
            c.mergeCharFormat(spaced);
        };

        for (const Spoiler& r : runs) {
            if (r.start > doc->findBlock(r.start).position()) widen(r.start - 1);
            widen(r.end - 1);
        }
    }

    QVector<Spoiler> inlineCodeRanges(QTextDocument* doc) {
        QVector<Spoiler> ranges;
        const auto spans = fragments(doc, [](const QTextBlock& b, QTextCharFormat& cf) { return isCode(cf) && !isCodeBlock(b); });
        for (const auto& s : spans) {
            if (!ranges.isEmpty() && ranges.last().end == s.pos) ranges.last().end += s.len;
            else ranges.append({ s.pos, s.pos + s.len });
        }

        // Room for the pill without touching the text: extra spacing after the
        // character before the code and after the code's last character.
        padRuns(doc, ranges);
        return ranges;
    }

    void drawAlertIcon(QPainter* p, Alert alert, const QRectF& box, const QColor& colour) {
        p->save();
        p->setRenderHint(QPainter::Antialiasing, true);
        p->setPen(QPen(colour, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p->setBrush(Qt::NoBrush);
        const QRectF r = box.adjusted(1.5, 1.5, -1.5, -1.5);
        const qreal cx = r.center().x();

        auto bang = [&](qreal top, qreal bottom) {
            p->drawLine(QPointF(cx, top), QPointF(cx, bottom));
            p->drawPoint(QPointF(cx, bottom + r.height() * 0.2));
        };

        switch (alert) {
            case Alert::Note:
                p->drawEllipse(r);
                p->drawLine(QPointF(cx, r.top() + r.height() * 0.45), QPointF(cx, r.bottom() - r.height() * 0.25));
                p->drawPoint(QPointF(cx, r.top() + r.height() * 0.28));
                break;

            case Alert::Tip: {
                const QRectF bulb(r.left() + r.width() * 0.18, r.top(), r.width() * 0.64, r.height() * 0.62);
                p->drawArc(bulb, -30 * 16, 240 * 16);
                p->drawLine(QPointF(cx - r.width() * 0.16, r.bottom() - r.height() * 0.2),
                            QPointF(cx + r.width() * 0.16, r.bottom() - r.height() * 0.2));
                p->drawLine(QPointF(cx - r.width() * 0.1, r.bottom()), QPointF(cx + r.width() * 0.1, r.bottom()));
                break;
            }

            case Alert::Important: {
                const QRectF body(r.left(), r.top(), r.width(), r.height() * 0.78);
                QPainterPath bubble;
                bubble.addRoundedRect(body, 2, 2);
                p->drawPath(bubble);
                p->drawLine(QPointF(r.left() + r.width() * 0.25, body.bottom()), QPointF(r.left() + r.width() * 0.2, r.bottom()));
                bang(body.top() + body.height() * 0.22, body.top() + body.height() * 0.5);
                break;
            }

            case Alert::Warning: {
                QPainterPath tri;
                tri.moveTo(cx, r.top());
                tri.lineTo(r.right(), r.bottom());
                tri.lineTo(r.left(), r.bottom());
                tri.closeSubpath();
                p->drawPath(tri);
                bang(r.top() + r.height() * 0.38, r.top() + r.height() * 0.6);
                break;
            }

            case Alert::Caution: {
                QPolygonF oct;
                for (int i = 0; i < 8; ++i) {
                    const qreal a = (22.5 + 45.0 * i) * M_PI / 180.0;
                    oct << QPointF(cx + std::cos(a) * r.width() / 2, r.center().y() + std::sin(a) * r.height() / 2);
                }
                p->drawPolygon(oct);
                bang(r.top() + r.height() * 0.25, r.top() + r.height() * 0.5);
                break;
            }
        }
        p->restore();
    }

    /** @brief The text object a formula is laid out as. */
    constexpr int kMathObjectType = QTextFormat::UserObject + 1;

    /** @brief Which of the document's formulas an object shows. */
    constexpr int kMathIndexProperty = QTextFormat::UserProperty + 3;

    /** @brief A formula is set this much larger than the text: Latin Modern runs small beside IBM Plex. */
    constexpr qreal kMathScale = 1.15;

    /**
     * @class MathObject
     * @brief Sizes and draws the formulas of one document.
     *
     * Qt lays an inline object out either sitting on the baseline or centred
     * on half the x-height, never with a depth of its own. Centred, it is
     * given just enough room above and below that the formula's own baseline
     * lands on the line's, which a fraction or a subscript needs.
     */
    class MathObject : public QObject, public QTextObjectInterface {
        Q_OBJECT
        Q_INTERFACES(QTextObjectInterface)
    public:
        explicit MathObject(QObject* parent) : QObject(parent) {}

        QVector<MathFormula::Handle> formulas;

        QSizeF intrinsicSize(QTextDocument*, int, const QTextFormat& format) override {
            const MathFormula::Handle f = formulas.value(format.intProperty(kMathIndexProperty));
            const QSizeF size = MathFormula::size(f);
            const qreal depth = MathFormula::descent(f), height = size.height() - depth;
            const qreal half = halfX(format);
            return QSizeF(size.width(), std::max({ size.height(), 2 * height - half, 2 * depth + half }));
        }

        void drawObject(QPainter* painter, const QRectF& rect, QTextDocument*, int, const QTextFormat& format) override {
            const MathFormula::Handle f = formulas.value(format.intProperty(kMathIndexProperty));
            const qreal height = MathFormula::size(f).height() - MathFormula::descent(f);
            // Where Qt put the baseline: half the x-height below the object's middle.
            const qreal baseline = rect.top() + (rect.height() + halfX(format)) / 2;
            MathFormula::paint(painter, f, QPointF(rect.left(), baseline - height));
        }

    private:
        static qreal halfX(const QTextFormat& format) {
            return QFontMetricsF(format.toCharFormat().font()).xHeight() / 2;
        }
    };

    /** @brief The handler for a document's formulas, made on first use. */
    MathObject* mathHandler(QTextDocument* doc) {
        if (auto* existing = doc->findChild<MathObject*>()) return existing;
        auto* handler = new MathObject(doc);
        doc->documentLayout()->registerHandler(kMathObjectType, handler);
        return handler;
    }

    // --- The server's emoji ---

    /** @brief See setCustomEmoji(). */
    CustomEmoji& customEmoji() {
        static CustomEmoji source;
        return source;
    }

    bool knownEmoji(quint64 id) { return customEmoji().known && customEmoji().known(id); }

    /** @brief The text object a server emoji is drawn as. */
    constexpr int kEmojiObjectType = QTextFormat::UserObject + 2;
    /** @brief Which emoji an object shows. */
    constexpr int kEmojiIdProperty = QTextFormat::UserProperty + 4;
    /** @brief How large it is drawn, either way. */
    constexpr int kEmojiSizeProperty = QTextFormat::UserProperty + 5;
    /** @brief How much of it stands above the baseline; the rest hangs below, as a written emoji's does. */
    constexpr int kEmojiRiseProperty = QTextFormat::UserProperty + 6;

    /**
     * @brief Where a written emoji's middle sits above the baseline, as a share of its size.
     *
     * Measured from the emoji font: its pictures stand mostly above the
     * line, so their middle is a little under a third of their height up, at
     * any size.
     */
    constexpr qreal kWrittenEmojiMiddle = 0.29;

    /** @brief Where an emoji stands while the Markdown is read: a token would be taken for a link. */
    const QChar kEmojiOpen(0xE000), kEmojiClose(0xE001);

    /**
     * @class CustomEmojiObject
     * @brief Draws the server's emoji where they stand in text, moving if they move.
     */
    class CustomEmojiObject : public QObject, public QTextObjectInterface {
        Q_OBJECT
        Q_INTERFACES(QTextObjectInterface)
    public:
        explicit CustomEmojiObject(QObject* parent) : QObject(parent) {}

        QSizeF intrinsicSize(QTextDocument*, int, const QTextFormat& format) override {
            // Qt hangs a baseline-aligned object below the baseline by the
            // font's descent; the rest of it stands above. The picture is
            // drawn from its top, so its top is kEmojiRiseProperty up.
            const qreal size = format.doubleProperty(kEmojiSizeProperty);
            const int descent = QFontMetrics(format.toCharFormat().font()).descent();
            return QSizeF(size + 2, format.doubleProperty(kEmojiRiseProperty) + descent);
        }

        void drawObject(QPainter* painter, const QRectF& rect, QTextDocument*, int, const QTextFormat& format) override {
            const int size = qRound(format.doubleProperty(kEmojiSizeProperty));
            const qreal ratio = painter->device() ? painter->device()->devicePixelRatioF() : 1.0;
            if (!customEmoji().picture) return;

            const QPixmap pm = customEmoji().picture(format.property(kEmojiIdProperty).toULongLong(), size, ratio);
            if (pm.isNull()) return;   // its picture is on its way

            const QSizeF shown = QSizeF(pm.size() / pm.devicePixelRatio()).scaled(QSizeF(size, size), Qt::KeepAspectRatio);
            // From the object's top down, past its bottom by what hangs below the baseline.
            painter->drawPixmap(QRectF(QPointF(rect.left() + 1 + (size - shown.width()) / 2, rect.top() + (size - shown.height()) / 2),
                                       shown), pm, QRectF(QPointF(0, 0), pm.size()));
        }
    };

    CustomEmojiObject* emojiHandler(QTextDocument* doc) {
        if (auto* existing = doc->findChild<CustomEmojiObject*>()) return existing;
        auto* handler = new CustomEmojiObject(doc);
        doc->documentLayout()->registerHandler(kEmojiObjectType, handler);
        return handler;
    }

    /** @brief A name, as text Markdown leaves alone: underscores would start emphasis. */
    QString literalName(const QString& name) {
        QString out = QLatin1Char(':') + name + QLatin1Char(':');
        out.replace(QLatin1Char('_'), QStringLiteral("\\_"));
        return out;
    }

    // --- How large emoji are drawn ---
    //
    // One rule for both kinds, written and the server's: beside text an emoji
    // is a little taller than the letters; a message that is nothing but
    // emoji, up to kMaxJumboEmoji of them, shows them at kJumboEmojiPixels.

    /** @brief The most emoji a message may have and still show them large. */
    constexpr int kMaxJumboEmoji = 27;
    /** @brief An emoji beside text, as a share of the font's size. */
    constexpr qreal kInlineEmojiScale = 1.375;
    /** @brief An emoji in a message of nothing but emoji, in pixels. */
    constexpr int kJumboEmojiPixels = 36;

    /** @brief The font's size in pixels: what the shares above are of. */
    qreal emPixels(const QFont& font) {
        const QFontInfo info(font);
        return info.pixelSize() > 0 ? info.pixelSize() : QFontMetricsF(font).height() / 1.2;
    }

    /** @brief How large an emoji is drawn, either way, in pixels. */
    int emojiPixels(const Style& style, bool jumbo) {
        return jumbo ? kJumboEmojiPixels : qRound(emPixels(style.font) * kInlineEmojiScale);
    }

    /**
     * @brief Whether @p text, the server's emoji already taken out, is only written emoji and space.
     * @param count Receives how many there are.
     */
    bool onlyWrittenEmoji(const QString& text, int* count) {
        *count = 0;
        QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, text);
        int start = 0;
        for (int end = static_cast<int>(graphemes.toNextBoundary()); end > 0; end = static_cast<int>(graphemes.toNextBoundary())) {
            const QString cluster = text.mid(start, end - start);
            start = end;
            if (cluster.trimmed().isEmpty()) continue;
            if (!synapsys::model::expressions::isEmojiReaction(cluster)) return false;
            ++*count;
        }
        return true;
    }

    /**
     * @brief Puts a placeholder where each of the server's emoji stands, its name where one is gone.
     * @param onlyEmoji Set to whether the text is nothing but emoji, theirs or written, and few enough to show large.
     */
    QString withEmojiPlaceholders(const QString& body, bool* onlyEmoji) {
        QString out;
        int last = 0, count = 0;
        QString rest;

        for (auto it = synapsys::model::expressions::emojiTokenPattern().globalMatch(body); it.hasNext();) {
            const auto m = it.next();
            out += QStringView(body).mid(last, m.capturedStart(0) - last);
            rest += QStringView(body).mid(last, m.capturedStart(0) - last);

            const quint64 id = m.captured(1).toULongLong();
            if (knownEmoji(id)) {
                out += kEmojiOpen + m.captured(1) + kEmojiClose;
                ++count;
            } else {
                out += literalName(m.captured(2));
                rest += QLatin1Char('x');
            }
            last = static_cast<int>(m.capturedEnd(0));
        }

        out += QStringView(body).mid(last);
        rest += QStringView(body).mid(last);

        if (onlyEmoji) {
            // Written emoji count too: "🎉 :party:" is all emoji.
            int written = 0;
            const bool all = onlyWrittenEmoji(rest, &written);
            *onlyEmoji = all && count + written > 0 && count + written <= kMaxJumboEmoji;
        }
        return out;
    }

    /**
     * @brief The font a written emoji is set in, as large as the server's emoji.
     *
     * In points, as the text around it is sized: a pixel size would lose to
     * the point size the text already carries. Converted at the text's own
     * ratio of points to pixels, so it comes out the same on any screen.
     */
    QTextCharFormat writtenEmojiFormat(const Style& style, bool jumbo) {
        QTextCharFormat format;
        format.setFontFamilies({ EmojiFont::familyName() });
        const qreal basePoints = style.font.pointSizeF() > 0 ? style.font.pointSizeF() : emPixels(style.font) * 0.75;
        format.setFontPointSize(emojiPixels(style, jumbo) * basePoints / emPixels(style.font));
        return format;
    }

    /** @brief @p f made the character that draws server emoji @p id, beside text in @p style's font. */
    QTextCharFormat emojiObjectFormat(QTextCharFormat f, quint64 id, const Style& style, bool jumbo) {
        const qreal size = emojiPixels(style, jumbo);
        f.setObjectType(kEmojiObjectType);
        f.setProperty(kEmojiIdProperty, id);
        f.setProperty(kEmojiSizeProperty, size);

        // Set in a written emoji's font, so it hangs below the baseline
        // as far as one does and its line is as tall; its middle where
        // a written emoji's is, and nothing cut off below.
        f.merge(writtenEmojiFormat(style, jumbo));
        const int descent = QFontMetrics(f.font()).descent();
        f.setProperty(kEmojiRiseProperty, std::max(size * (0.5 + kWrittenEmojiMiddle), size - descent));
        f.setVerticalAlignment(QTextCharFormat::AlignBaseline);
        return f;
    }

    void styleCustomEmoji(QTextDocument* doc, const Style& style, bool jumbo) {
        static const QRegularExpression placeholder(QString(kEmojiOpen) + QStringLiteral("([0-9]{1,20})") + QString(kEmojiClose));
        bool any = false;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            // From the end, so earlier positions in the block stay where they were.
            const QString text = b.text();
            QVector<QRegularExpressionMatch> found;
            for (auto it = placeholder.globalMatch(text); it.hasNext();) found.append(it.next());

            for (int i = static_cast<int>(found.size()) - 1; i >= 0; --i) {
                const auto& m = found[i];
                QTextCursor c(doc);
                c.setPosition(b.position() + static_cast<int>(m.capturedStart(0)));
                c.setPosition(b.position() + static_cast<int>(m.capturedEnd(0)), QTextCursor::KeepAnchor);
                c.insertText(QString(QChar::ObjectReplacementCharacter),
                             emojiObjectFormat(c.charFormat(), m.captured(1).toULongLong(), style, jumbo));
                any = true;
            }
        }

        if (any) emojiHandler(doc);
    }

    /** @brief The format of the character that stands for a formula. */
    QTextCharFormat mathFormat(QTextCharFormat base, int index, const Style& style) {
        base.setObjectType(kMathObjectType);
        base.setProperty(kMathIndexProperty, index);
        base.setVerticalAlignment(QTextCharFormat::AlignMiddle);
        base.setFont(style.font);
        base.setFontFixedPitch(false);
        return base;
    }

    qreal mathPixelSize(const Style& style) {
        return QFontInfo(style.font).pixelSize() * kMathScale;
    }

    // Most formulas one message sets: each is a parse and a layout, and a message
    // of nothing else would make every build of its row a stall. The first ones
    // count; the rest stay as the code they were written as.
    constexpr int kMaxFormulas = 64;

    // ```math blocks, as GitHub writes display math: a run of code blocks in
    // that language becomes one formula of its own, set at the left edge like
    // the rest of the message, if it renders; if it does not, it stays the
    // code it was written as. Each one tried takes one of @p budget.
    void renderMathBlocks(QTextDocument* doc, const Style& style, int& budget) {
        struct Run { int first, last; };
        QVector<Run> runs;
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            if (!isCodeBlock(b) || b.blockFormat().stringProperty(QTextFormat::BlockCodeLanguage).compare(QLatin1String("math"), Qt::CaseInsensitive) != 0)
                continue;

            const QTextBlock prev = b.previous();
            if (!runs.isEmpty() && prev.isValid() && prev.blockNumber() == runs.last().last) runs.last().last = b.blockNumber();
            else runs.append({ b.blockNumber(), b.blockNumber() });
        }

        // The first of them are the ones tried.
        const int tried = std::min<int>(runs.size(), std::max(budget, 0));
        budget -= tried;

        // Back to front: collapsing a run renumbers the blocks after it.
        for (int r = tried - 1; r >= 0; --r) {
            const QTextBlock first = doc->findBlockByNumber(runs[r].first);
            const QTextBlock last = doc->findBlockByNumber(runs[r].last);
            QStringList lines;
            for (QTextBlock b = first; b.isValid() && b.blockNumber() <= runs[r].last; b = b.next()) lines << b.text();

            const MathFormula::Handle formula = MathFormula::render(lines.join(QLatin1Char('\n')), mathPixelSize(style), style.text, true);
            if (!formula) continue;

            MathObject* handler = mathHandler(doc);
            handler->formulas.append(formula);

            QTextCursor c(doc);
            c.setPosition(first.position());
            c.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
            c.removeSelectedText();

            QTextBlockFormat bf;
            bf.setAlignment(Qt::AlignLeft);
            bf.setTopMargin(6);
            bf.setBottomMargin(6);
            c.setBlockFormat(bf);

            QTextCharFormat plain;
            plain.setFont(style.font);
            c.setBlockCharFormat(plain);
            c.insertText(QString(QChar::ObjectReplacementCharacter), mathFormat(plain, handler->formulas.size() - 1, style));
        }
    }

    // $`...`$, GitHub's inline math: code between two dollar signs. The three
    // become one formula on the line, if it renders. Each one tried takes one of @p budget.
    void renderInlineMath(QTextDocument* doc, const Style& style, int& budget) {
        struct Range { int start, end; };
        QVector<Range> ranges;
        const auto spans = fragments(doc, [](const QTextBlock& b, QTextCharFormat& cf) { return isCode(cf) && !isCodeBlock(b); });
        for (const auto& sp : spans) {
            if (!ranges.isEmpty() && ranges.last().end == sp.pos) ranges.last().end += sp.len;
            else ranges.append({ sp.pos, sp.pos + sp.len });
        }

        // Only the ones between two dollar signs on one line are formulas; the first of those are tried.
        QVector<Range> formulas;
        for (const Range& r : std::as_const(ranges)) {
            if (r.start < 1 || doc->characterAt(r.start - 1) != QLatin1Char('$') || doc->characterAt(r.end) != QLatin1Char('$')) continue;
            if (doc->findBlock(r.start - 1) != doc->findBlock(r.end)) continue;
            formulas.append(r);
        }
        const int tried = std::min<int>(formulas.size(), std::max(budget, 0));
        budget -= tried;

        // Back to front: setting one changes the positions after it.
        for (int i = tried - 1; i >= 0; --i) {
            const Range r = formulas[i];

            QTextCursor c(doc);
            c.setPosition(r.start);
            c.setPosition(r.end, QTextCursor::KeepAnchor);
            const MathFormula::Handle formula = MathFormula::render(c.selectedText(), mathPixelSize(style), style.text, false);
            if (!formula) continue;

            MathObject* handler = mathHandler(doc);
            handler->formulas.append(formula);

            c.setPosition(r.start - 1);
            const QTextCharFormat around = [&] { QTextCursor a(doc); a.setPosition(r.start); return a.charFormat(); }();
            c.setPosition(r.end + 1, QTextCursor::KeepAnchor);

            QTextCharFormat base = around;
            base.clearProperty(QTextFormat::FontFixedPitch);
            base.clearProperty(QTextFormat::FontFamilies);
            c.insertText(QString(QChar::ObjectReplacementCharacter), mathFormat(base, handler->formulas.size() - 1, style));
        }
    }

    /** @brief Marks the characters of a mention, so their pill can be found after later edits. */
    constexpr int kMentionProperty = QTextFormat::UserProperty + 1;

    /** @brief A role mention's own colour, carried on its characters to the pill. */
    constexpr int kMentionColourProperty = QTextFormat::UserProperty + 2;

    // Mentions and channel links are literal "<@id>" and "<#id>" text after
    // import; each becomes "@name" or "#name", marked for a pill, unless it
    // sits in code, where it stays exactly as typed. A channel is also a link,
    // which only this client knows how to follow.
    void styleMentions(QTextDocument* doc, const NameForId& nameForId, bool allowEveryone, const Style& style,
                       const NameForId& nameForChannel, const Roles& roles) {
        static const QRegularExpression token(QStringLiteral("<@([0-9]{1,20}|everyone|here)>|<#([0-9]{1,20})>|<@&([0-9]{1,20})>"));

        QTextCharFormat mention;
        mention.setForeground(style.mentionText);
        mention.setFontWeight(QFont::DemiBold);
        mention.setProperty(kMentionProperty, true);

        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            int from = 0;
            while (true) {
                const QRegularExpressionMatch m = token.match(b.text(), from);
                if (!m.hasMatch()) break;
                const int pos = b.position() + m.capturedStart(0);
                from = m.capturedEnd(0);
                if (codeAt(doc, pos)) continue;

                QTextCursor c(doc);
                c.setPosition(pos);
                c.setPosition(pos + m.capturedLength(0), QTextCursor::KeepAnchor);
                QTextCharFormat f = c.charFormat();
                QString shown;

                if (m.capturedLength(3) > 0) {
                    // A role: named when it can be, a pill in its own colour
                    // only when the server let it ping.
                    if (!roles.name) continue;
                    const quint64 id = m.captured(3).toULongLong();
                    shown = QLatin1Char('@') + roles.name(id);
                    if (roles.pinging.contains(id)) {
                        f.merge(mention);
                        const QColor own = roles.colour ? roles.colour(id) : QColor();
                        if (own.isValid()) {
                            f.setForeground(own);
                            f.setProperty(kMentionColourProperty, own);
                        }
                    }
                } else if (m.capturedLength(2) > 0) {
                    if (!nameForChannel) continue;
                    const QString name = nameForChannel(m.captured(2).toULongLong());
                    shown = QLatin1Char('#') + name;
                    f.merge(mention);
                    f.setAnchor(true);
                    f.setAnchorHref(QLatin1String(kChannelLinkScheme) + m.captured(2));
                    f.setFontUnderline(false);
                } else {
                    const QString target = m.captured(1);
                    const bool broadcast = target == QLatin1String("everyone") || target == QLatin1String("here");
                    shown = QLatin1Char('@') + (broadcast ? target : (nameForId ? nameForId(target.toULongLong()) : target));
                    if (!broadcast || allowEveryone) f.merge(mention);

                    // A person is a link to their card too, which says whose
                    // username stands behind the name the pill shows.
                    if (!broadcast) {
                        f.setAnchor(true);
                        f.setAnchorHref(QLatin1String(kUserLinkScheme) + target);
                        f.setFontUnderline(false);
                    }
                }

                c.insertText(shown, f);
                from = m.capturedStart(0) + shown.size();
            }
        }
    }

    // Each pill that carries a colour of its own, by where it starts.
    QHash<int, QColor> mentionColours(QTextDocument* doc, const QVector<Spoiler>& ranges) {
        QHash<int, QColor> colours;
        for (const Spoiler& r : ranges) {
            QTextCursor c(doc);
            c.setPosition(r.start + 1);
            const QVariant own = c.charFormat().property(kMentionColourProperty);
            if (own.isValid()) colours.insert(r.start, own.value<QColor>());
        }
        return colours;
    }

    QVector<Spoiler> mentionRanges(QTextDocument* doc) {
        QVector<Spoiler> ranges;
        const auto spans = fragments(doc, [](const QTextBlock&, QTextCharFormat& cf) {
            return cf.boolProperty(kMentionProperty);
        });

        // One pill per mention, even two side by side, which share a run of
        // formatting: each starts at its own '@' or '#'.
        for (const auto& sp : spans) {
            for (int p = sp.pos; p < sp.pos + sp.len; ++p) {
                const QChar c = doc->characterAt(p);
                const bool starts = c == QLatin1Char('@') || c == QLatin1Char('#');
                if (!ranges.isEmpty() && ranges.last().end == p && !starts) ranges.last().end = p + 1;
                else if (!ranges.isEmpty() && ranges.last().end == p && starts) ranges.append({ p, p + 1 });
                else if (ranges.isEmpty() || ranges.last().end != p) ranges.append({ p, p + 1 });
            }
        }

        padRuns(doc, ranges);
        return ranges;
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

    void enlargeEmoji(QTextDocument* doc, const Style& style, bool jumbo) {
        // As large as the server's emoji beside them: the same rule, the same size.
        const QTextCharFormat format = writtenEmojiFormat(style, jumbo);
        for (QTextBlock b = doc->begin(); b.isValid(); b = b.next()) {
            const auto ranges = EmojiTextUtils::emojiFormatRanges(b.text(), style.font, 1.0, 0);
            for (const auto& r : ranges) {
                QTextCursor c(doc);
                c.setPosition(b.position() + r.start);
                c.setPosition(b.position() + r.start + r.length, QTextCursor::KeepAnchor);
                c.mergeCharFormat(format);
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

    // A rounded outline, a shaded header, stripes on every other row, and
    // rules between the cells, from where the layout put each cell's text.
    void paintTable(QPainter* p, QTextDocument* doc, QTextTable* table, const Style& style) {
        QAbstractTextDocumentLayout* layout = doc->documentLayout();
        const int rows = table->rows(), cols = table->columns();
        if (rows == 0 || cols == 0) return;

        // The layout's frame rectangle is not where the table is drawn, but
        // its width is the table's, margins included.
        auto textRect = [&](const QTextTableCell& cell, bool last) {
            return layout->blockBoundingRect((last ? cell.lastCursorPosition() : cell.firstCursorPosition()).block());
        };

        QVector<qreal> rowTop, colLeft;
        for (int row = 0; row < rows; ++row) {
            qreal top = textRect(table->cellAt(row, 0), false).top();
            for (int col = 1; col < cols; ++col) top = std::min(top, textRect(table->cellAt(row, col), false).top());
            rowTop.append(top - kCellPadY);
        }

        for (int col = 0; col < cols; ++col) colLeft.append(textRect(table->cellAt(0, col), false).left() - kCellPadX);
        qreal bottom = rowTop.last();
        for (int col = 0; col < cols; ++col) bottom = std::max(bottom, textRect(table->cellAt(rows - 1, col), true).bottom() + kCellPadY);
        rowTop.append(bottom);

        const QTextTableFormat tf = table->format();
        const qreal width = layout->frameBoundingRect(table).width() - tf.leftMargin() - tf.rightMargin();

        const QRectF box = QRectF(colLeft.first(), rowTop.first(), width, bottom - rowTop.first()).adjusted(0.5, 0.5, -0.5, -0.5);
        QPainterPath outline;
        outline.addRoundedRect(box, 6, 6);

        p->save();
        p->setClipPath(outline);
        QColor header = style.codeBackground;
        header.setAlpha(std::min(255, header.alpha() * 2));
        p->fillRect(QRectF(box.left(), rowTop[0], box.width(), rowTop[1] - rowTop[0]), header);
        for (int row = 2; row < rows; row += 2)
            p->fillRect(QRectF(box.left(), rowTop[row], box.width(), rowTop[row + 1] - rowTop[row]), style.codeBackground);

        p->setPen(QPen(style.codeBorder, 1));
        for (int row = 2; row < rows; ++row)
            p->drawLine(QPointF(box.left(), rowTop[row] + 0.5), QPointF(box.right(), rowTop[row] + 0.5));
        for (int col = 1; col < cols; ++col)
            p->drawLine(QPointF(colLeft[col] + 0.5, box.top()), QPointF(colLeft[col] + 0.5, box.bottom()));
        if (rows > 1) {
            p->setPen(QPen(style.rule, 1));
            p->drawLine(QPointF(box.left(), rowTop[1] + 0.5), QPointF(box.right(), rowTop[1] + 0.5));
        }
        p->setClipping(false);

        p->setPen(QPen(style.codeBorder, 1));
        p->setBrush(Qt::NoBrush);
        p->drawPath(outline);
        p->restore();
    }
}

Built build(const QString& body, const NameForId& nameForId, bool allowEveryone, const Style& style, int width,
            const NameForId& nameForChannel, const Roles& roles) {
    Built built;
    built.doc = makeDocument(style, width);
    bool onlyEmoji = false;
    built.doc->setMarkdown(MessageMarkup::withHardLineBreaks(withEmojiPlaceholders(body, &onlyEmoji)), kFeatures);

    replaceImages(built.doc.get(), style);
    styleBlocks(built.doc.get(), style);

    // Before anything records positions: a title is shorter than its marker.
    built.alerts = styleAlerts(built.doc.get(), style);
    shrinkQuoteSeparators(built.doc.get());

    // Before code is measured and pilled: a formula is neither.
    int formulaBudget = kMaxFormulas;
    renderMathBlocks(built.doc.get(), style, formulaBudget);
    renderInlineMath(built.doc.get(), style, formulaBudget);

    styleMentions(built.doc.get(), nameForId, allowEveryone, style, nameForChannel, roles);

    // Before anything records positions: a custom emoji's placeholder is
    // longer than the one character it becomes, and a spoiler recorded
    // before would cover the wrong text, leaving the secret in the open.
    styleCustomEmoji(built.doc.get(), style, onlyEmoji);
    built.spoilers = extractSpoilers(built.doc.get());

    built.codeBlocks = codeRuns(built.doc.get());
    padCodeRuns(built.doc.get(), built.codeBlocks);
    highlightCode(built.doc.get(), built.codeBlocks, style);

    enlargeEmoji(built.doc.get(), style, onlyEmoji);

    built.inlineCode = inlineCodeRanges(built.doc.get());
    built.mentions = mentionRanges(built.doc.get());
    built.mentionColours = mentionColours(built.doc.get(), built.mentions);
    built.tasks = countTasks(built.doc.get());

    built.doc->setTextWidth(std::max(1, width));
    return built;
}

Built buildPlain(const QString& text, const Style& style, int width) {
    Built built;
    built.doc = makeDocument(style, width);
    built.doc->setPlainText(text);
    enlargeEmoji(built.doc.get(), style, false);
    return built;
}

void paint(QPainter* painter, const Built& built, const QPointF& topLeft, const Style& style, const QSet<int>& revealed,
           const QVector<QAbstractTextDocumentLayout::Selection>& selections) {
    if (!built.doc) return;

    painter->save();
    painter->translate(topLeft);

    QAbstractTextDocumentLayout* layout = built.doc->documentLayout();
    painter->setRenderHint(QPainter::Antialiasing, true);

    // Code blocks sit in a rounded box across the full width.
    for (const BlockRun& run : built.codeBlocks) {
        const QRectF top    = layout->blockBoundingRect(built.doc->findBlockByNumber(run.first));
        const QRectF bottom = layout->blockBoundingRect(built.doc->findBlockByNumber(run.last));
        const QRectF box(0.5, top.top() - kCodePad + 0.5, built.doc->textWidth() - 1,
                         bottom.bottom() - top.top() + 2 * kCodePad - 1);
        painter->setPen(QPen(style.codeBorder, 1));
        painter->setBrush(style.codeBackground);
        painter->drawRoundedRect(box, 6, 6);
    }

    for (QTextTable* table : tablesIn(built.doc->rootFrame())) paintTable(painter, built.doc.get(), table, style);

    // Inline code is a small pill, a little wider than its text.
    for (const Spoiler& code : built.inlineCode) {
        for (const QRectF& r : rectsFor(built.doc.get(), code.start, code.end)) {
            painter->setPen(QPen(style.codeBorder, 1));
            painter->setBrush(style.codeBackground);
            painter->drawRoundedRect(r.adjusted(-kInlinePad + 1, 1.5, -1, -1.5), 4, 4);
        }
    }

    // Mentions are a pill in the accent's colour,
    // so they stand out of the line without shouting.
    if (!built.mentions.isEmpty()) {
        QColor pill = style.mention;
        pill.setAlpha(style.dark ? 105 : 60);
        painter->setPen(Qt::NoPen);
        for (const Spoiler& m : built.mentions) {
            // A role in its own colour; the rest in the accent.
            QColor wash = built.mentionColours.value(m.start, style.mention);
            wash.setAlpha(pill.alpha());
            painter->setBrush(wash);
            for (const QRectF& r : rectsFor(built.doc.get(), m.start, m.end))
                painter->drawRoundedRect(r.adjusted(-kInlinePad + 1, 1, -1, -1), 4, 4);
        }
    }

    // A quote is drawn indented; the bar down its left edge is drawn here, in
    // an alert's colour for an alert, with its icon beside the title.
    QSet<int> alertBlocks;
    for (const BlockRun& run : built.alerts) {
        const QColor colour = alertColour(run.alert, style.dark);
        const QTextBlock first = built.doc->findBlockByNumber(run.first);
        const QRectF top    = layout->blockBoundingRect(first);
        const QRectF bottom = layout->blockBoundingRect(built.doc->findBlockByNumber(run.last));
        painter->fillRect(QRectF(0, top.top(), 3, bottom.bottom() - top.top()), colour);

        const QTextLine line = first.layout()->lineAt(0);
        const qreal size = std::min<qreal>(14, line.height() - 2);
        drawAlertIcon(painter, run.alert,
                      QRectF(top.left() + first.blockFormat().leftMargin(), top.top() + line.y() + (line.height() - size) / 2,
                             size, size), colour);
        for (int n = run.first; n <= run.last; ++n) alertBlocks.insert(n);
    }

    for (QTextBlock b = built.doc->begin(); b.isValid(); b = b.next()) {
        if (b.blockFormat().intProperty(QTextFormat::BlockQuoteLevel) <= 0 || alertBlocks.contains(b.blockNumber())) continue;
        const QRectF r = layout->blockBoundingRect(b);
        painter->fillRect(QRectF(0, r.top(), 3, r.height()), style.rule);
    }

    QAbstractTextDocumentLayout::PaintContext ctx;
    ctx.palette.setColor(QPalette::Text, style.text);
    ctx.palette.setColor(QPalette::Link, style.link);
    ctx.selections = selections;
    built.doc->documentLayout()->draw(painter, ctx);

    // Covered, not recoloured: colour emoji ignore the text colour, so a
    // recoloured spoiler would still show them.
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

void setCustomEmoji(const CustomEmoji& source) {
    customEmoji() = source;
}

QTextCharFormat customEmojiFormat(const QTextCharFormat& base, quint64 id, const QFont& font) {
    Style style;
    style.font = font;
    return emojiObjectFormat(base, id, style, false);
}

void registerCustomEmoji(QTextDocument* doc) {
    emojiHandler(doc);
}

quint64 customEmojiId(const QTextFormat& format) {
    return format.objectType() == kEmojiObjectType ? format.property(kEmojiIdProperty).toULongLong() : 0;
}

QString plainExcerpt(const QString& text, const NameForId& nameForId, int maxChars, const NameForId& nameForChannel,
                     const NameForId& nameForRole) {
    // Laid out only to strip the syntax; its fonts never matter.
    SafeDocument doc;

    // A sticker is said by its name; the server's emoji by theirs.
    QString body = MessageMarkup::body(text);

    // A line is wanted, not the message: parsing all of a 96 KB text to keep a
    // hundred characters of it is what a long parent made every strip pay.
    if (const qsizetype most = qsizetype(maxChars) * 16; maxChars > 0 && body.size() > most) {
        body.truncate(most);
        if (body.back().isHighSurrogate()) body.chop(1);
    }

    if (const auto sticker = synapsys::model::expressions::stickerTokenPattern().match(body); sticker.hasMatch()) {
        const QString said = QCoreApplication::translate("MessageDocument", "label.stickerExcerpt").arg(sticker.captured(2));
        return maxChars > 0 && said.size() > maxChars ? said.left(maxChars) + QChar(0x2026) : said;
    }

    QString named;
    int last = 0;
    for (auto it = synapsys::model::expressions::emojiTokenPattern().globalMatch(body); it.hasNext();) {
        const auto m = it.next();
        named += QStringView(body).mid(last, m.capturedStart(0) - last);
        named += literalName(m.captured(2));
        last = static_cast<int>(m.capturedEnd(0));
    }
    named += QStringView(body).mid(last);

    doc.setMarkdown(MessageMarkup::withHardLineBreaks(named), kFeatures);
    QString plain = doc.toPlainText();
    plain.remove(QChar::ObjectReplacementCharacter);
    plain.remove(QChar(0x200B));

    static const QRegularExpression spoiler(QStringLiteral("\\|\\|(.+?)\\|\\|"));
    plain.replace(spoiler, QStringLiteral("████"));

    // An alert's marker reads as its title.
    for (QRegularExpressionMatch m = alertMarker().match(plain); m.hasMatch(); m = alertMarker().match(plain))
        plain.replace(m.capturedStart(0), m.capturedLength(0), alertTitle(alertFrom(m.captured(1))) + QLatin1Char(':'));
    plain = MessageMarkup::render(plain, nameForId, nameForChannel, nameForRole).text.simplified();

    // Only pictures or files, and a preview still says something.
    if (plain.isEmpty()) {
        const auto files = MessageMarkup::files(text);
        const auto images = MessageMarkup::attachments(text).size();
        if (files.size() == 1)
            plain = files[0].kind == MessageMarkup::FileAttachment::Kind::Video
                ? QCoreApplication::translate("MessageDocument", "label.oneVideo")
                : QCoreApplication::translate("MessageDocument", "label.oneFile").arg(files[0].name);
        else if (files.size() > 1) plain = QCoreApplication::translate("MessageDocument", "label.manyFiles").arg(files.size());
        else if (images == 1) plain = QCoreApplication::translate("MessageDocument", "label.oneImage");
        else if (images > 1) plain = QCoreApplication::translate("MessageDocument", "label.manyImages").arg(images);
    }

    if (maxChars > 0 && plain.size() > maxChars)
        plain = plain.left(maxChars).trimmed() + QChar(0x2026);
    return plain;
}

}

#include "MessageDocument.moc"
