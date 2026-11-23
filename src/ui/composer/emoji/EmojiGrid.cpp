#include "EmojiGrid.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"
#include "src/content/EmojiFont.h"
#include "src/theme/ThemeColors.h"
#include "src/media/ExpressionCatalog.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QStyle>

#include <algorithm>

namespace {
    constexpr int kPad = 6;        ///< Left and right of the cells.
    constexpr int kHeading = 28;   ///< A heading's height.
    constexpr int kSectionGap = 6; ///< Below a section's last row.
    constexpr int kIconEdge = 16;  ///< A heading's icon.

    QColor themed(const char* role) {
        return synapsys::theme::ThemeColors::instance().color(QLatin1String(role));
    }
}

EmojiGrid::EmojiGrid(QWidget* parent) : QAbstractScrollArea(parent) {
    setObjectName(QStringLiteral("emojiGrid"));
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    viewport()->setMouseTracking(true);
    viewport()->setAutoFillBackground(false);
}

void EmojiGrid::setSections(QVector<Section> sections, int cell, int columns) {
    sections_ = std::move(sections);
    cellWanted_ = std::max(16, cell);
    columnsWanted_ = std::max(0, columns);

    hover_ = { -1, -1 };
    current_ = -1;

    relayout();
    verticalScrollBar()->setValue(0);
    updateCurrentSection();
    viewport()->update();
}

void EmojiGrid::setEmptyText(const QString& text) {
    emptyText_ = text;
    if (sections_.isEmpty()) viewport()->update();
}

void EmojiGrid::scrollToSection(int index) {
    if (index < 0 || index >= placed_.size()) return;

    verticalScrollBar()->setValue(placed_.at(index).top);

    // At the end of the list a short section cannot reach the top; it is still the one asked for.
    if (current_ != index) {
        current_ = index;
        emit currentSectionChanged(index);
    }
}

const EmojiGrid::Item* EmojiGrid::firstItem() const {
    for (const Section& s : sections_)
        if (!s.items.isEmpty()) return &s.items.first();
    return nullptr;
}

int EmojiGrid::widthFor(int columns, int cell) const {
    return 2 * kPad + columns * cell + style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, verticalScrollBar());
}

void EmojiGrid::relayout() {
    const int room = std::max(1, viewport()->width() - 2 * kPad);

    if (columnsWanted_ > 0) {
        columns_ = columnsWanted_;
        cell_ = std::max(16, room / columns_);
    } else {
        cell_ = cellWanted_;
        columns_ = std::max(1, room / cell_);
    }

    placed_.resize(sections_.size());
    int y = 0;
    for (int i = 0; i < sections_.size(); ++i) {
        Placed& p = placed_[i];
        p.top = y;
        p.itemsTop = y + kHeading;
        const int rows = (static_cast<int>(sections_.at(i).items.size()) + columns_ - 1) / columns_;
        p.bottom = p.itemsTop + rows * cell_ + kSectionGap;
        y = p.bottom;
    }

    contentHeight_ = y;

    QScrollBar* bar = verticalScrollBar();
    bar->setRange(0, std::max(0, contentHeight_ - viewport()->height()));
    bar->setPageStep(viewport()->height());
    bar->setSingleStep(cell_ / 2);
}

QRect EmojiGrid::cellRect(int section, int index) const {
    const Placed& p = placed_.at(section);
    const int row = index / columns_, column = index % columns_;
    return QRect(kPad + column * cell_, p.itemsTop + row * cell_ - verticalScrollBar()->value(), cell_, cell_);
}

QPair<int, int> EmojiGrid::itemAt(const QPoint& pos) const {
    const int y = pos.y() + verticalScrollBar()->value();
    const int x = pos.x() - kPad;
    if (x < 0 || x >= columns_ * cell_) return { -1, -1 };

    for (int s = 0; s < placed_.size(); ++s) {
        const Placed& p = placed_.at(s);
        if (y < p.itemsTop || y >= p.bottom - kSectionGap) continue;
        const int index = ((y - p.itemsTop) / cell_) * columns_ + x / cell_;
        if (index < sections_.at(s).items.size()) return { s, index };
        return { -1, -1 };
    }
    return { -1, -1 };
}

void EmojiGrid::updateCurrentSection() {
    const int y = verticalScrollBar()->value() + 1;
    int at = placed_.isEmpty() ? -1 : 0;
    for (int s = 0; s < placed_.size(); ++s)
        if (placed_.at(s).top <= y) at = s;

    // Scrolled to the very end, the last section is the one being looked at.
    if (!placed_.isEmpty() && verticalScrollBar()->value() >= verticalScrollBar()->maximum() && verticalScrollBar()->maximum() > 0)
        at = std::max(at, static_cast<int>(placed_.size()) - 1);

    if (at != current_) {
        current_ = at;
        emit currentSectionChanged(at);
    }
}

void EmojiGrid::paintEvent(QPaintEvent* event) {
    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QRect visible = event->rect();

    if (sections_.isEmpty()) {
        painter.setPen(themed("text-faint"));
        painter.drawText(viewport()->rect().adjusted(16, 16, -16, -16), Qt::AlignCenter | Qt::TextWordWrap, emptyText_);
        return;
    }

    const int scroll = verticalScrollBar()->value();
    const qreal ratio = devicePixelRatioF();
    auto& catalog = synapsys::utils::ExpressionCatalog::instance();

    QFont headingFont = font();
    headingFont = synapsys::theme::textFont(synapsys::theme::Text::Label, headingFont);
    headingFont.setWeight(QFont::DemiBold);
    headingFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.4);

    QFont glyphFont = EmojiFont::font(20);
    glyphFont.setPixelSize(qRound(cell_ * 0.7));

    for (int s = 0; s < sections_.size(); ++s) {
        const Placed& p = placed_.at(s);
        if (p.bottom - scroll < visible.top() || p.top - scroll > visible.bottom()) continue;
        const Section& section = sections_.at(s);

        // The heading: its icon, then its title in small capitals.
        QRect heading(kPad + 2, p.top - scroll, viewport()->width() - 2 * kPad, kHeading);
        int textLeft = heading.left();
        if (!section.icon.isNull()) {
            const QRect iconRect(heading.left(), heading.center().y() - kIconEdge / 2 + 1, kIconEdge, kIconEdge);
            painter.drawPixmap(iconRect, section.icon);
            textLeft = iconRect.right() + 7;
        }

        painter.setFont(headingFont);
        painter.setPen(themed("text-muted"));
        const QRect textRect(textLeft, heading.top(), heading.right() - textLeft, heading.height());
        painter.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft,
                         painter.fontMetrics().elidedText(section.title.toUpper(), Qt::ElideRight, textRect.width()));

        for (int i = 0; i < section.items.size(); ++i) {
            const QRect cell = cellRect(s, i);
            if (cell.bottom() < visible.top()) continue;
            if (cell.top() > visible.bottom()) break;
            const Item& item = section.items.at(i);

            if (hover_ == qMakePair(s, i)) {
                QPainterPath path;
                path.addRoundedRect(QRectF(cell).adjusted(1, 1, -1, -1), 6, 6);
                painter.fillPath(path, themed("hover-surface"));
            }

            if (item.customId != 0) {
                const int inset = item.sticker ? 6 : qRound(cell_ * 0.15);
                const QRect box = cell.adjusted(inset, inset, -inset, -inset);
                const synapsys::theme::DisplayPrefs::Play play(hover_ == qMakePair(s, i));
                const QPixmap pm = catalog.picture(item.customId, box.width(), ratio, item.sticker);
                if (!pm.isNull()) {
                    const QSize shown = (pm.size() / pm.devicePixelRatio()).scaled(box.size(), Qt::KeepAspectRatio);
                    painter.drawPixmap(QRect(box.center() - QPoint(shown.width() / 2 - 1, shown.height() / 2 - 1), shown), pm);
                }
            } else {
                painter.setFont(glyphFont);
                painter.setPen(themed("text-primary"));
                painter.drawText(cell, Qt::AlignCenter, item.glyph);
            }
        }
    }
}

void EmojiGrid::resizeEvent(QResizeEvent* event) {
    QAbstractScrollArea::resizeEvent(event);
    relayout();
    updateCurrentSection();
}

void EmojiGrid::scrollContentsBy(int, int) {
    hover_ = itemAt(viewport()->mapFromGlobal(QCursor::pos()));
    updateCurrentSection();
    viewport()->update();
}

void EmojiGrid::mouseMoveEvent(QMouseEvent* event) {
    const auto at = itemAt(event->position().toPoint());
    if (at == hover_) return;

    hover_ = at;
    viewport()->setCursor(at.first >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    viewport()->update();
    if (at.first >= 0) emit hovered(sections_.at(at.first).items.at(at.second));
}

void EmojiGrid::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const auto at = itemAt(event->position().toPoint());
    if (at.first >= 0) emit activated(sections_.at(at.first).items.at(at.second));
}

void EmojiGrid::leaveEvent(QEvent* event) {
    QAbstractScrollArea::leaveEvent(event);
    if (hover_.first < 0) return;
    hover_ = { -1, -1 };
    viewport()->update();
}
