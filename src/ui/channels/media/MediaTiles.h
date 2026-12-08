/** @file MediaTiles.h @brief MediaView's tiles, each its picture filling it, its title along its foot, a mark for what it is; included by MediaView.cpp alone. */

#pragma once

#include "MediaViewParts.h"

class MediaTileDelegate : public QStyledItemDelegate {
public:
    MediaTileDelegate(const MediaView* view, const QString* current, const QString* playing, int gap, QObject* parent)
        : QStyledItemDelegate(parent), view_(view), current_(current), playing_(playing), gap_(gap) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        const synapsys::theme::DisplayPrefs::Play play(option.state & QStyle::State_MouseOver);
        const MediaView::Item* item = view_->itemById(index.data(kIdRole).toString());
        if (!item) return;

        const QRect tile = option.rect.adjusted(0, 0, -gap_, -gap_);
        const bool current = (current_ && item->id == *current_) || (playing_ && item->id == *playing_);
        const bool pointed = option.state & QStyle::State_MouseOver;

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        QPainterPath shape;
        shape.addRoundedRect(QRectF(tile).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        painter->fillPath(shape, token("bg-elevated"));
        painter->setClipPath(shape);

        // Its picture, filling the tile and cut to it; a sound without one, its gradient.
        bool drawn = false;
        if (!item->picture.id.isEmpty()) {
            const QSize cover = pictureSize(item->picture, tile.size(), true);
            const auto frame = AttachmentImages::instance().frameFor(item->picture, cover, false);
            if (frame.state == AttachmentImages::State::Ready && !frame.pixmap.isNull()) {
                painter->drawPixmap(QRect(tile.center() - QPoint(cover.width() / 2, cover.height() / 2), cover), frame.pixmap);
                drawn = true;
            }
        }
        if (!drawn && item->kind == MediaView::Kind::Audio) {
            synapsys::ui::cover::paint(*painter, QRectF(tile), item->sound.id);
            drawn = true;
        }

        // What it is: a video's play mark always; a picture's or a link's glyph where it has no picture to show.
        const int glyph = 20;
        const QRect middle(tile.center().x() - glyph / 2, tile.center().y() - glyph / 2 - 8, glyph, glyph);
        if (item->kind == MediaView::Kind::Video) {
            if (drawn) {
                QColor shade = token("bg-base");
                shade.setAlpha(170);
                painter->setPen(Qt::NoPen);
                painter->setBrush(shade);
                painter->drawEllipse(QRectF(middle).adjusted(-9, -9, 9, 9));
            }
            painter->drawPixmap(middle.translated(1, 0), synapsys::ui::tintedIcon(kPlayIcon, glyph, token(drawn ? "text-bright" : "text-faint")));
        } else if (!drawn) {
            painter->drawPixmap(middle, synapsys::ui::tintedIcon(item->kind == MediaView::Kind::Link ? kExternalIcon : kPictureIcon,
                                                                     glyph, token("text-faint")));
        }

        // A sound, on its cover or its gradient: its mark in a corner, so it is not taken for a picture.
        if (item->kind == MediaView::Kind::Audio && drawn) {
            const QRect badge(tile.left() + 6, tile.top() + 6, 20, 20);
            QColor shade = token("bg-base");
            shade.setAlpha(200);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shade);
            painter->drawRoundedRect(badge, 4, 4);
            painter->drawPixmap(badge.adjusted(3, 3, -3, -3), synapsys::ui::tintedIcon(kWaveIcon, 14, token("text-bright")));
        }

        // A video's length, and a link's mark, in a corner.
        QFont small = option.font;
        small = synapsys::theme::textFont(synapsys::theme::Text::FinePrint, small);
        const QFontMetrics sm(small);
        painter->setFont(small);

        const qint64 lengthMs = item->kind == MediaView::Kind::Video ? item->video.durationMs
                              : item->kind == MediaView::Kind::Audio ? item->sound.durationMs : 0;
        if (lengthMs > 0) {
            const QString length = FileGlyph::durationText(lengthMs);
            const QRect badge(tile.right() - sm.horizontalAdvance(length) - 14, tile.top() + 6, sm.horizontalAdvance(length) + 8, sm.height() + 2);
            QColor shade = token("bg-base");
            shade.setAlpha(200);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shade);
            painter->drawRoundedRect(badge, 4, 4);
            painter->setPen(token("text-bright"));
            painter->drawText(badge, Qt::AlignCenter, length);
        }

        if (item->kind == MediaView::Kind::Link && drawn) {
            const QRect badge(tile.right() - 26, tile.top() + 6, 20, 20);
            QColor shade = token("bg-base");
            shade.setAlpha(200);
            painter->setPen(Qt::NoPen);
            painter->setBrush(shade);
            painter->drawRoundedRect(badge, 4, 4);
            painter->drawPixmap(badge.adjusted(3, 3, -3, -3), synapsys::ui::tintedIcon(kExternalIcon, 14, token("text-bright")));
        }

        // Its title, along its foot, as large as a list's words.
        QFont caption = option.font;
        caption = synapsys::theme::textFont(synapsys::theme::Text::Meta, caption);
        const QFontMetrics cm(caption);
        painter->setFont(caption);
        const int bar = cm.height() + 10;
        const QRect foot(tile.left(), tile.bottom() - bar + 1, tile.width(), bar);
        QColor shade = token("bg-base");
        shade.setAlpha(205);
        painter->fillRect(foot, shade);
        painter->setPen(token("text-primary"));
        painter->drawText(foot.adjusted(8, 0, -8, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          cm.elidedText(item->title, Qt::ElideRight, foot.width() - 16));

        // Its edge: the accent for the one open, lighter for the one pointed at.
        painter->setClipping(false);
        painter->setBrush(Qt::NoBrush);
        if (current) {
            painter->setPen(QPen(token("accent"), 2));
            painter->drawRoundedRect(QRectF(tile).adjusted(1, 1, -1, -1), 6, 6);
        } else {
            painter->setPen(QPen(token(pointed ? "border-hover" : "border"), 1));
            painter->drawRoundedRect(QRectF(tile).adjusted(0.5, 0.5, -0.5, -0.5), 6, 6);
        }
        painter->restore();
    }

private:
    const MediaView* view_;
    const QString* current_;
    const QString* playing_;
    int gap_;
};

/** @brief Tiles: a grid filling its width, or a strip scrolled across. */
class MediaTileList : public QListWidget {
public:
    MediaTileList(bool strip, QWidget* parent) : QListWidget(parent), strip_(strip) {
        setObjectName(strip ? QStringLiteral("mediaStrip") : QStringLiteral("mediaGrid"));
        setFrameShape(QFrame::NoFrame);
        setSelectionMode(QAbstractItemView::NoSelection);
        setMouseTracking(true);
        setMovement(QListView::Static);
        setUniformItemSizes(true);
        setSpacing(0);

        if (strip) {
            setViewMode(QListView::ListMode);
            setFlow(QListView::LeftToRight);
            setWrapping(false);
            setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
            setFixedHeight(kStripHeight + 12);
        } else {
            setViewMode(QListView::IconMode);
            setResizeMode(QListView::Adjust);
            setWrapping(true);
            setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
            setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        }

        QObject::connect(&AttachmentImages::instance(), &AttachmentImages::changed, viewport(), qOverload<>(&QWidget::update));
    }

    /** @return The size of one cell: a tile and the gap after it. */
    QSize cell() const { return cell_; }

    /** @brief Works out the cell for the width it has now, and sizes every item to it. */
    void relayout() {
        if (strip_) {
            // As the board has it: the tiles sharing the width, scrolled across only when there are too many to.
            const int across = std::max(1, viewport()->width());
            const int share = across / std::max(1, count());
            const int width = share >= kStripTileMinWidth ? std::min(share, kStripTileWidth) : kStripTileWidth;
            cell_ = QSize(width, kStripHeight);
        } else {
            // Measured as the view lays its rows out: the widest the viewport gets, less the room it keeps for a
            // scroll bar whether one shows or not. The viewport's own width has lost that room already once a bar
            // shows: taken off twice, the last column goes empty. A row ends at its last pixel, so one less.
            const bool keepsRoom = verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff
                                && !style()->pixelMetric(QStyle::PM_ScrollView_ScrollBarOverlap, nullptr, verticalScrollBar());
            const int frame = style()->styleHint(QStyle::SH_ScrollView_FrameOnlyAroundContents, nullptr, this)
                            ? 2 * style()->pixelMetric(QStyle::PM_DefaultFrameWidth, nullptr, this) : 0;
            const int bar = keepsRoom ? style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, verticalScrollBar()) + frame : 0;
            const int across = std::max(1, maximumViewportSize().width() - bar - 1);
            const int columns = std::max(1, (across + kTileGap) / (kTileMinWidth + kTileGap));
            const int width = std::max(80, across / columns);
            cell_ = QSize(width, int((width - kTileGap) * 0.75) + kTileGap);
            setGridSize(cell_);
        }

        for (int i = 0; i < count(); ++i) item(i)->setSizeHint(cell_);
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QListWidget::resizeEvent(event);
        if (event->size().width() != event->oldSize().width()) relayout();
    }

private:
    bool strip_;
    QSize cell_;
};
