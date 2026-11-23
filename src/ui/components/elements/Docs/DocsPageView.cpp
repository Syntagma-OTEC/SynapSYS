#include "DocsPageView.h"
#include "src/theme/Typography.h"

#include "src/ui/components/elements/Attachments/FileGlyph.h"
#include "src/store/AttachmentImages.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTextBlock>
#include <QTextCursor>

#include <algorithm>
#include <cmath>

namespace docs = synapsys::utils::docs;
using synapsys::utils::AttachmentImages;
using synapsys::utils::MessageMarkup::Attachment;
using synapsys::utils::MessageMarkup::FileAttachment;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("DocsPageView", key); }

    constexpr int kPadX = 30;
    constexpr int kPadY = 22;
    constexpr int kGap = 12;
    /** @brief The widest the words run, for lines that can still be read. */
    constexpr int kMaxTextWidth = 860;
    /** @brief How many rows of files a page shows as rows; its words after the last are one stretch. */
    constexpr int kMaxMediaRows = 100;
    /** @brief The tallest a picture alone in its row is, and pictures side by side. */
    constexpr int kMaxSingleHeight = 480;
    constexpr int kMaxRowHeight = 260;
    constexpr int kMinRowHeight = 90;
    constexpr int kFileCardHeight = 64;
    constexpr int kFileCardMaxWidth = 360;
    constexpr int kRadius = 8;
    constexpr int kCaptionGap = 6;

    /** @return Height over width of a file as shown: its own, or a video's usual. */
    qreal aspectOf(const docs::Media& m) {
        if (m.kind == docs::Media::Kind::Picture && m.picture.width > 0 && m.picture.height > 0)
            return qreal(m.picture.height) / m.picture.width;
        if (m.kind == docs::Media::Kind::Video && m.file.width > 0 && m.file.height > 0)
            return qreal(m.file.height) / m.file.width;
        return 9.0 / 16.0;
    }

    /** @return How wide a file is at most, as it is: never drawn larger than it is. */
    int naturalWidthOf(const docs::Media& m) {
        if (m.kind == docs::Media::Kind::Picture && m.picture.width > 0) return m.picture.width;
        if (m.kind == docs::Media::Kind::Video && m.file.width > 0) return m.file.width;
        return 1 << 16;
    }


    QColor withAlpha(QColor c, int alpha) {
        c.setAlpha(alpha);
        return c;
    }
}

DocsPageView::DocsPageView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("docsPage"));
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    // A picture arriving, or an animation moving on, if it is one of this page's.
    connect(&AttachmentImages::instance(), &AttachmentImages::changed, this, [this](const QString& id) {
        for (const auto& m : std::as_const(media_))
            if (m.id() == id || m.picture.id == id) { update(); return; }
    });
}

void DocsPageView::setContent(const Content& content) {
    content_ = content;
    anchor_ = focus_ = Mark{};
    selecting_ = false;
    rebuild();
}

void DocsPageView::setNames(const MessageDocument::NameForId& people, const MessageDocument::NameForId& channels) {
    people_ = people;
    channels_ = channels;
    rebuild();
}

MessageDocument::Style DocsPageView::style() const {
    const QPalette& pal = palette();
    const QColor ink = pal.text().color();
    const bool dark = pal.base().color().lightness() < 128;

    MessageDocument::Style s;
    s.font = font();
    s.text = ink;
    s.mention = pal.highlight().color();
    s.mentionText = ink;
    s.link = dark ? QColor(0, 168, 252) : QColor(0, 103, 224);
    s.dark = dark;
    s.codeBackground = withAlpha(ink, dark ? 14 : 12);
    s.codeBorder = withAlpha(ink, 40);
    s.rule = withAlpha(ink, 70);
    s.spoiler = withAlpha(ink, 90);
    return s;
}

void DocsPageView::rebuild() {
    media_ = docs::mediaOf(content_.media);
    blocks_.clear();

    const MessageDocument::Style st = style();
    int rows = 0;
    QString rest;   // The words after the last row that is shown, as one stretch.
    const auto flushRest = [&] {
        if (rest.isEmpty()) return;
        Block block;
        block.kind = docs::Block::Kind::Markdown;
        block.built = MessageDocument::build(rest, people_, false, st, 600, channels_);
        blocks_.push_back(std::move(block));
        rest.clear();
    };

    for (const docs::Block& b : docs::blocks(content_.body)) {
        // Past a number of rows, the page's words run on as one stretch and the rest of its rows are left out:
        // a document for each of thousands of one-line stretches would freeze every reader's window.
        if (rows >= kMaxMediaRows) {
            if (b.kind == docs::Block::Kind::Markdown) rest += (rest.isEmpty() ? QString() : QStringLiteral("\n\n")) + b.markdown;
            continue;
        }

        Block block;
        block.kind = b.kind;

        if (b.kind == docs::Block::Kind::Markdown) {
            // Built once; a new width only lays it out again.
            block.built = MessageDocument::build(b.markdown, people_, false, st, 600, channels_);
        } else {
            ++rows;
            for (const docs::FileSlot& place : b.places) {
                Item item;
                item.caption = place.caption;
                if (const docs::Media* m = docs::find(media_, place.key)) item.media = *m;
                else item.missing = true;
                block.items.append(item);
            }
        }
        blocks_.push_back(std::move(block));
    }
    flushRest();

    // The footer, a document of its own: whatever the words end in, a list or a quote, it does not run on.
    if (!content_.footer.isEmpty()) {
        Block block;
        block.footer = true;
        block.built = MessageDocument::build(content_.footer, people_, false, st, 600, channels_);
        blocks_.push_back(std::move(block));
    }

    laidOutWidth_ = -1;
    relayout();
}

void DocsPageView::relayout() {
    const int width = std::min(this->width() - 2 * kPadX, kMaxTextWidth);
    if (width <= 0) return;

    laidOutWidth_ = this->width();

    // The title, large, and under it who last edited it.
    QFont titleFont = synapsys::theme::textFont(synapsys::theme::Text::Display, font());
    titleFont.setWeight(QFont::DemiBold);
    const QRect titleRect = QFontMetrics(titleFont).boundingRect(QRect(0, 0, width, 10000), Qt::TextWordWrap, content_.title);
    titleBox_ = QRect(kPadX, kPadY, width, titleRect.height());

    QFont metaFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    const int metaHeight = content_.meta.isEmpty() ? 0 : QFontMetrics(metaFont).height();
    metaBox_ = QRect(kPadX, titleBox_.bottom() + 1 + 6, width, metaHeight);

    int y = metaBox_.bottom() + 1 + 2 * kGap;
    const QVector<Heading> before = headings_;
    headings_.clear();
    footerRule_ = footerTitleBox_ = QRect();

    for (Block& b : blocks_) {
        // Under the page's words, a line across them, and the footer's title under it.
        if (b.footer) {
            footerRule_ = QRect(kPadX, y + kGap, width, 1);
            y = footerRule_.bottom() + 1 + 2 * kGap;
            if (!content_.footerTitle.isEmpty()) {
                footerTitleBox_ = QRect(kPadX, y, width, QFontMetrics(metaFont).height());
                y = footerTitleBox_.bottom() + 1 + 6;
            }
        }

        b.top = y;
        if (b.kind == docs::Block::Kind::Markdown) {
            b.built.doc->setTextWidth(width);
            b.height = int(std::ceil(b.built.doc->size().height()));

            // Its headings, for the outline: the page's own.
            if (b.footer) {
                y += b.height + kGap;
                continue;
            }
            QAbstractTextDocumentLayout* layout = b.built.doc->documentLayout();
            for (QTextBlock tb = b.built.doc->begin(); tb.isValid(); tb = tb.next()) {
                const int level = tb.blockFormat().headingLevel();
                if (level < 1 || level > 3 || tb.text().trimmed().isEmpty()) continue;
                headings_.append(Heading{ level, tb.text().simplified(), y + int(layout->blockBoundingRect(tb).top()) });
            }
        } else {
            b.height = layoutRow(b, kPadX, y, width);
        }
        y += b.height + kGap;
    }

    contentHeight_ = y + kPadY;
    setMinimumHeight(contentHeight_);
    update();

    // Said only when the outline itself changed: a new width moves the headings, not what they are.
    bool same = before.size() == headings_.size();
    for (int i = 0; same && i < headings_.size(); ++i)
        same = before[i].level == headings_[i].level && before[i].text == headings_[i].text;
    if (!same) emit headingsChanged();
}

int DocsPageView::layoutRow(Block& block, int left, int top, int width) const {
    const int n = int(block.items.size());
    if (n == 0) return 0;

    const int cell = (width - kGap * (n - 1)) / n;
    QFont captionFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
    const QFontMetrics cm(captionFont);

    // Pictures and videos side by side share a height: the lowest any of them needs, within bounds.
    int shared = n == 1 ? kMaxSingleHeight : kMaxRowHeight;
    for (const Item& item : block.items) {
        if (item.missing || item.media.kind == docs::Media::Kind::File) continue;
        const int w = std::min(cell, naturalWidthOf(item.media));
        shared = std::min(shared, std::max(kMinRowHeight, int(w * aspectOf(item.media))));
    }

    int height = 0;
    for (int i = 0; i < n; ++i) {
        Item& item = block.items[i];
        const int x = left + i * (cell + kGap);

        if (item.missing || item.media.kind == docs::Media::Kind::File) {
            item.box = QRect(x, top, std::min(cell, kFileCardMaxWidth), kFileCardHeight);
        } else {
            // Its own shape, never wider than its cell nor taller than the row.
            int h = shared;
            int w = int(h / aspectOf(item.media));
            if (w > cell) {
                w = cell;
                h = int(w * aspectOf(item.media));
            }
            item.box = QRect(n == 1 ? x : x + (cell - w) / 2, top, w, h);
        }

        item.captionBox = QRect();
        if (!item.caption.isEmpty()) {
            const QRect r = cm.boundingRect(QRect(0, 0, cell, 1000), Qt::TextWordWrap | Qt::AlignHCenter, item.caption);
            item.captionBox = QRect(x, item.box.bottom() + 1 + kCaptionGap, cell, std::min(r.height(), cm.lineSpacing() * 3));
        }

        height = std::max(height, (item.captionBox.isNull() ? item.box.bottom() : item.captionBox.bottom()) + 1 - top);
    }

    return height;
}

void DocsPageView::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRect dirty = event->rect();
    const QPalette& pal = palette();

    // The title, and who edited it last.
    QFont titleFont = synapsys::theme::textFont(synapsys::theme::Text::Display, font());
    titleFont.setWeight(QFont::DemiBold);
    p.setFont(titleFont);
    p.setPen(pal.text().color());
    p.drawText(titleBox_, Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop, content_.title);

    if (!content_.meta.isEmpty()) {
        QFont metaFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        p.setFont(metaFont);
        p.setPen(pal.placeholderText().color());
        p.drawText(metaBox_, Qt::AlignLeft | Qt::AlignVCenter,
                   QFontMetrics(metaFont).elidedText(content_.meta, Qt::ElideRight, metaBox_.width()));
    }

    if (footerRule_.isValid()) {
        p.fillRect(footerRule_, withAlpha(pal.text().color(), 40));
        if (footerTitleBox_.isValid()) {
            QFont metaFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
            p.setFont(metaFont);
            p.setPen(pal.placeholderText().color());
            p.drawText(footerTitleBox_, Qt::AlignLeft | Qt::AlignVCenter,
                       QFontMetrics(metaFont).elidedText(content_.footerTitle, Qt::ElideRight, footerTitleBox_.width()));
        }
    }

    const MessageDocument::Style st = style();
    const auto [from, to] = ordered();
    const bool selection = from.block >= 0 && !(from == to);

    for (int i = 0; i < int(blocks_.size()); ++i) {
        const Block& b = blocks_[i];
        if (b.top > dirty.bottom() || b.top + b.height < dirty.top()) continue;

        if (b.kind == docs::Block::Kind::Media) {
            for (const Item& item : b.items) paintItem(p, item);
            continue;
        }

        // What comments are about under the selection: a warm wash and line; a suggestion's old text struck through.
        QVector<QAbstractTextDocumentLayout::Selection> marked;
        for (const Highlight& h : std::as_const(highlights_)) {
            if (h.block != i || h.length <= 0) continue;
            QTextCursor cursor(b.built.doc.get());
            const int last = b.built.doc->characterCount() - 1;
            cursor.setPosition(std::clamp(h.from, 0, last));
            cursor.setPosition(std::clamp(h.from + h.length, 0, last), QTextCursor::KeepAnchor);
            QTextCharFormat format;
            if (h.suggestion) {
                format.setBackground(withAlpha(st.dark ? QColor(255, 138, 143) : QColor(192, 57, 43), st.dark ? 36 : 28));
                format.setForeground(st.dark ? QColor(255, 138, 143) : QColor(176, 42, 30));
                format.setFontStrikeOut(true);
            } else {
                const QColor amber = st.dark ? QColor(232, 184, 96) : QColor(176, 120, 20);
                format.setBackground(withAlpha(amber, st.dark ? 48 : 40));
                format.setFontUnderline(true);
                format.setUnderlineColor(amber);
            }
            marked.append({ cursor, format });
        }
        if (selection && i >= from.block && i <= to.block) {
            QTextCursor cursor(b.built.doc.get());
            cursor.setPosition(i == from.block ? from.position : 0);
            cursor.setPosition(i == to.block ? to.position : b.built.doc->characterCount() - 1, QTextCursor::KeepAnchor);
            QTextCharFormat format;
            format.setBackground(pal.highlight());
            format.setForeground(pal.highlightedText());
            marked.append({ cursor, format });
        }

        MessageDocument::paint(&p, b.built, QPointF(kPadX, b.top), st, b.revealed, marked);
    }
}

void DocsPageView::paintItem(QPainter& p, const Item& item) const {
    const QPalette& pal = palette();
    const QColor ink = pal.text().color();
    const QColor faint = withAlpha(ink, 40);

    QPainterPath clip;
    clip.addRoundedRect(QRectF(item.box), kRadius, kRadius);

    auto placeholder = [&](const QString& words) {
        p.setPen(QPen(faint, 1));
        p.setBrush(withAlpha(ink, 10));
        p.drawRoundedRect(QRectF(item.box).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
        p.setPen(pal.placeholderText().color());
        p.drawText(item.box, Qt::AlignCenter | Qt::TextWordWrap, words);
    };

    if (item.missing) {
        placeholder(text("label.docsMediaMissing"));
    } else if (item.media.kind == docs::Media::Kind::File) {
        // A card: its kind, its name, its size.
        const FileAttachment& f = item.media.file;
        p.setPen(QPen(faint, 1));
        p.setBrush(withAlpha(ink, 8));
        p.drawRoundedRect(QRectF(item.box).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);

        const QRectF glyph(item.box.left() + 12, item.box.top() + 10, 36, item.box.height() - 20);
        FileGlyph::paint(&p, glyph, f.name, pal.base().color(), ink);

        const QRect words = item.box.adjusted(int(glyph.right()) - item.box.left() + 12, 10, -12, -10);
        QFont nameFont = font();
        nameFont.setWeight(QFont::DemiBold);
        p.setFont(nameFont);
        p.setPen(ink);
        p.drawText(words.adjusted(0, 0, 0, -words.height() / 2), Qt::AlignLeft | Qt::AlignBottom,
                   QFontMetrics(nameFont).elidedText(f.name, Qt::ElideMiddle, words.width()));

        p.setFont(font());
        p.setPen(pal.placeholderText().color());
        p.drawText(words.adjusted(0, words.height() / 2 + 2, 0, 0), Qt::AlignLeft | Qt::AlignTop, FileGlyph::sizeText(f.bytes));
    } else {
        // A picture, or a video's poster, at its own shape; nothing behind it.
        const Attachment& picture = item.media.picture;
        bool drawn = false;

        if (!picture.id.isEmpty()) {
            const auto frame = AttachmentImages::instance().frameFor(picture, item.box.size(), false);
            if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull()) {
                p.save();
                p.setClipPath(clip);
                p.drawPixmap(item.box, frame.pixmap);
                p.restore();
                drawn = true;
            } else if (frame.state == AttachmentImages::State::Failed) {
                placeholder(text("label.docsMediaFailed"));
                drawn = true;
            }
        }

        if (!drawn) placeholder(item.media.kind == docs::Media::Kind::Video ? QString() : text("label.docsMediaLoading"));

        if (item.media.kind == docs::Media::Kind::Video) {
            // Click to play: a round button in the middle, its length in the corner.
            const int d = std::min(52, std::min(item.box.width(), item.box.height()) / 2);
            const QRectF circle(item.box.center().x() - d / 2.0, item.box.center().y() - d / 2.0, d, d);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 150));
            p.drawEllipse(circle);

            p.setBrush(Qt::white);
            const qreal s = d * 0.36;
            const QPointF c = circle.center() + QPointF(s * 0.18, 0);
            p.drawPolygon(QPolygonF({ c + QPointF(-s / 2, -s * 0.6), c + QPointF(-s / 2, s * 0.6), c + QPointF(s * 0.6, 0) }));

            if (item.media.file.durationMs > 0) {
                const QString length = FileGlyph::durationText(item.media.file.durationMs);
                const QFontMetrics fm(font());
                const QRect badge(item.box.right() - fm.horizontalAdvance(length) - 18, item.box.bottom() - fm.height() - 12,
                                  fm.horizontalAdvance(length) + 10, fm.height() + 4);

                p.setBrush(QColor(0, 0, 0, 160));
                p.drawRoundedRect(badge, 4, 4);
                p.setPen(Qt::white);
                p.setFont(font());
                p.drawText(badge, Qt::AlignCenter, length);
            }
        }
    }

    if (!item.captionBox.isNull()) {
        QFont captionFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, font());
        p.setFont(captionFont);
        p.setPen(pal.placeholderText().color());
        p.drawText(item.captionBox, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, item.caption);
    }
}

void DocsPageView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (width() != laidOutWidth_) relayout();
}

void DocsPageView::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    // A new theme or font: the words are built in them.
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::FontChange) rebuild();
}

int DocsPageView::textBlockAt(const QPoint& pos) const {
    for (int i = 0; i < int(blocks_.size()); ++i) {
        const Block& b = blocks_[i];
        if (b.kind == docs::Block::Kind::Markdown && pos.y() >= b.top && pos.y() < b.top + b.height
            && pos.x() >= kPadX && pos.x() < kPadX + int(b.built.doc->textWidth()))
            return i;
    }
    return -1;
}

DocsPageView::Mark DocsPageView::markAt(const QPoint& pos) const {
    // The block of words nearest the point, above or below it.
    int best = -1;
    int bestDistance = INT_MAX;

    for (int i = 0; i < int(blocks_.size()); ++i) {
        const Block& b = blocks_[i];
        if (b.kind != docs::Block::Kind::Markdown) continue;
        const int distance = pos.y() < b.top ? b.top - pos.y() : pos.y() >= b.top + b.height ? pos.y() - (b.top + b.height) + 1 : 0;
        if (distance < bestDistance) {
            best = i;
            bestDistance = distance;
        }
    }

    if (best < 0) return Mark{};

    const Block& b = blocks_[best];
    const QPointF local(std::clamp<qreal>(pos.x() - kPadX, 0, b.built.doc->textWidth() - 1),
                        std::clamp<qreal>(pos.y() - b.top, 0, b.height - 1));
    const int position = b.built.doc->documentLayout()->hitTest(local, Qt::FuzzyHit);
    return Mark{ best, std::max(0, position) };
}

QPair<int, int> DocsPageView::itemAt(const QPoint& pos) const {
    for (int i = 0; i < int(blocks_.size()); ++i)
        for (int j = 0; j < blocks_[i].items.size(); ++j)
            if (blocks_[i].items[j].box.contains(pos)) return { i, j };
    return { -1, -1 };
}

QPair<DocsPageView::Mark, DocsPageView::Mark> DocsPageView::ordered() const {
    return focus_ < anchor_ ? qMakePair(focus_, anchor_) : qMakePair(anchor_, focus_);
}

void DocsPageView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    pressedAt_ = event->position().toPoint();

    // A file is opened on release, where it was pressed.
    if (itemAt(pressedAt_).first >= 0) return;

    anchor_ = focus_ = markAt(pressedAt_);
    selecting_ = anchor_.block >= 0;
    update();
}

void DocsPageView::mouseMoveEvent(QMouseEvent* event) {
    const QPoint pos = event->position().toPoint();

    if (selecting_ && (event->buttons() & Qt::LeftButton)) {
        focus_ = markAt(pos);
        update();
        return;
    }

    // What a click would do here.
    const int block = textBlockAt(pos);
    if (itemAt(pos).first >= 0) {
        setCursor(Qt::PointingHandCursor);
    } else if (block >= 0 && !MessageDocument::linkAt(blocks_[block].built, pos - QPoint(kPadX, blocks_[block].top)).href.isEmpty()) {
        setCursor(Qt::PointingHandCursor);
    } else if (block >= 0) {
        setCursor(Qt::IBeamCursor);
    } else {
        unsetCursor();
    }
}

void DocsPageView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    const QPoint pos = event->position().toPoint();
    const bool click = (pos - pressedAt_).manhattanLength() < QApplication::startDragDistance();
    selecting_ = false;

    // Suggesting: what was just selected is offered at once.
    if (!click) {
        if (const auto anchor = selectionAnchor(); anchor && suggesting_ && canComment_) {
            // Heap menu, shown without waiting: it goes with its parent if the page is closed under it.
            auto* menu = new QMenu(this);
            menu->setAttribute(Qt::WA_DeleteOnClose);
            addCommentActions(menu, *anchor);
            menu->popup(event->globalPosition().toPoint());
        }
        return;
    }

    // A click, not a drag: what is under it acts, and nothing stays selected.
    anchor_ = focus_ = Mark{};
    update();

    const auto [blockIndex, itemIndex] = itemAt(pos);
    if (blockIndex >= 0 && itemAt(pressedAt_) == qMakePair(blockIndex, itemIndex)) {
        activate(blocks_[blockIndex].items[itemIndex]);
        return;
    }

    const int block = textBlockAt(pos);
    if (block < 0) return;

    Block& b = blocks_[block];
    const QPointF local = pos - QPoint(kPadX, b.top);

    const int spoiler = MessageDocument::spoilerAt(b.built, local);
    if (spoiler >= 0) {
        if (b.revealed.contains(spoiler)) b.revealed.remove(spoiler);
        else b.revealed.insert(spoiler);
        update();
        return;
    }

    const MessageDocument::Link link = MessageDocument::linkAt(b.built, local);
    if (!link.href.isEmpty()) {
        emit linkActivated(link.href, link.text);
        return;
    }

    // Marked text: the comment it is for.
    const int position = markAt(pos).position;
    for (const Highlight& h : std::as_const(highlights_))
        if (h.block == block && position >= h.from && position <= h.from + h.length) {
            emit highlightActivated(h.id);
            return;
        }
}

void DocsPageView::mouseDoubleClickEvent(QMouseEvent* event) {
    // A word, as anywhere text is read.
    const Mark at = markAt(event->position().toPoint());
    if (at.block < 0 || textBlockAt(event->position().toPoint()) < 0) return;

    QTextCursor cursor(blocks_[at.block].built.doc.get());
    cursor.setPosition(at.position);
    cursor.select(QTextCursor::WordUnderCursor);
    anchor_ = Mark{ at.block, cursor.selectionStart() };
    focus_ = Mark{ at.block, cursor.selectionEnd() };
    selecting_ = false;
    update();
}

void DocsPageView::activate(const Item& item) {
    if (item.missing) return;

    switch (item.media.kind) {
        case docs::Media::Kind::Picture: {
            // Every picture of the page, to page through.
            QVector<Attachment> pictures;
            int index = 0;
            for (const Block& b : std::as_const(blocks_))
                for (const Item& other : b.items) {
                    if (other.missing || other.media.kind != docs::Media::Kind::Picture) continue;
                    if (&other == &item) index = int(pictures.size());
                    pictures.append(other.media.picture);
                }
            emit pictureActivated(pictures, index);
            break;
        }

        case docs::Media::Kind::Video:
            emit videoActivated(item.media.file, item.media.picture);
            break;

        case docs::Media::Kind::File:
            emit fileActivated(item.media.file);
            break;
    }
}

QString DocsPageView::selectedText() const {
    const auto [from, to] = ordered();
    if (from.block < 0 || from == to) return {};

    QStringList parts;
    for (int i = from.block; i <= to.block && i < int(blocks_.size()); ++i) {
        const Block& b = blocks_[i];
        if (b.kind != docs::Block::Kind::Markdown) continue;
        QTextCursor cursor(b.built.doc.get());
        cursor.setPosition(i == from.block ? from.position : 0);
        cursor.setPosition(i == to.block ? to.position : b.built.doc->characterCount() - 1, QTextCursor::KeepAnchor);

        QString part = cursor.selectedText();
        part.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        part.replace(QChar::LineSeparator, QLatin1Char('\n'));
        part.remove(QChar::ObjectReplacementCharacter);
        parts << part;
    }
    return parts.join(QStringLiteral("\n\n"));
}

void DocsPageView::selectAll() {
    int first = -1, last = -1;
    for (int i = 0; i < int(blocks_.size()); ++i)
        if (blocks_[i].kind == docs::Block::Kind::Markdown) {
            if (first < 0) first = i;
            last = i;
        }

    if (first < 0) return;

    anchor_ = Mark{ first, 0 };
    focus_ = Mark{ last, blocks_[last].built.doc->characterCount() - 1 };
    update();
}

void DocsPageView::keyPressEvent(QKeyEvent* event) {
    if (event->matches(QKeySequence::Copy)) {
        const QString selected = selectedText();
        if (!selected.isEmpty()) QApplication::clipboard()->setText(selected);
        return;
    }

    if (event->matches(QKeySequence::SelectAll)) {
        selectAll();
        return;
    }
    QWidget::keyPressEvent(event);
}

void DocsPageView::contextMenuEvent(QContextMenuEvent* event) {
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    QAction* copy = menu->addAction(text("action.copy"));
    copy->setEnabled(!selectedText().isEmpty());
    connect(copy, &QAction::triggered, this, [this] { QApplication::clipboard()->setText(selectedText()); });
    connect(menu->addAction(text("action.selectAll")), &QAction::triggered, this, &DocsPageView::selectAll);

    if (const auto anchor = selectionAnchor(); anchor && canComment_) {
        menu->addSeparator();
        addCommentActions(menu, *anchor);
    }
    menu->popup(event->globalPos());
}

void DocsPageView::addCommentActions(QMenu* menu, const Anchor& anchor) {
    connect(menu->addAction(text("action.docsComment")), &QAction::triggered, this, [this, anchor] { emit commentRequested(anchor); });
    if (suggesting_)
        connect(menu->addAction(text("action.docsSuggest")), &QAction::triggered, this, [this, anchor] { emit suggestRequested(anchor); });
}

std::optional<DocsPageView::Anchor> DocsPageView::selectionAnchor() const {
    const auto [from, to] = ordered();
    if (from.block < 0 || from == to || from.block != to.block || from.block >= int(blocks_.size())) return std::nullopt;

    // Within one stretch of the page's own words: the footer is not the page's, a row of files has no text.
    const Block& b = blocks_[from.block];
    if (b.kind != docs::Block::Kind::Markdown || b.footer) return std::nullopt;

    QTextCursor cursor(b.built.doc.get());
    cursor.setPosition(from.position);
    cursor.setPosition(to.position, QTextCursor::KeepAnchor);
    QString quote = cursor.selectedText();
    quote.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    quote.replace(QChar::LineSeparator, QLatin1Char('\n'));
    quote.replace(QChar::Nbsp, QLatin1Char(' '));
    if (quote.trimmed().isEmpty() || quote.contains(QChar::ObjectReplacementCharacter)) return std::nullopt;
    return Anchor{ from.block, from.position, quote };
}

void DocsPageView::setHighlights(const QVector<Highlight>& highlights) {
    highlights_ = highlights;
    update();
}

void DocsPageView::setCommenting(bool comment, bool suggesting) {
    canComment_ = comment;
    suggesting_ = comment && suggesting;
}

int DocsPageView::yOf(int block, int position) const {
    if (block < 0 || block >= int(blocks_.size()) || blocks_[block].kind != docs::Block::Kind::Markdown) return -1;

    const Block& b = blocks_[block];
    const QTextBlock text = b.built.doc->findBlock(std::clamp(position, 0, b.built.doc->characterCount() - 1));
    if (!text.isValid() || !text.layout()) return b.top;
    const QTextLine line = text.layout()->lineForTextPosition(position - text.position());
    const qreal top = b.built.doc->documentLayout()->blockBoundingRect(text).top();
    return b.top + int(top + (line.isValid() ? line.y() : 0));
}

QStringList DocsPageView::blockTexts() const {
    QStringList out;
    for (const Block& b : blocks_) {
        if (b.kind != docs::Block::Kind::Markdown || b.footer) {
            out << QString();
            continue;
        }
        QString t = b.built.doc->toPlainText();
        t.replace(QChar::Nbsp, QLatin1Char(' '));
        out << t;
    }
    return out;
}
