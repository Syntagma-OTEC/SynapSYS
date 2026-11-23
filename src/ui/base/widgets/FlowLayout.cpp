#include "FlowLayout.h"

#include <QWidget>

#include <algorithm>

FlowLayout::FlowLayout(QWidget* parent, int spacing) : QLayout(parent), spacing_(spacing) {
    setContentsMargins(0, 0, 0, 0);
}

FlowLayout::~FlowLayout() {
    while (QLayoutItem* item = takeAt(0)) delete item;
}

void FlowLayout::addItem(QLayoutItem* item) { items_.append(item); }

int FlowLayout::count() const { return int(items_.size()); }

QLayoutItem* FlowLayout::itemAt(int index) const {
    return index >= 0 && index < items_.size() ? items_.at(index) : nullptr;
}

QLayoutItem* FlowLayout::takeAt(int index) {
    return index >= 0 && index < items_.size() ? items_.takeAt(index) : nullptr;
}

Qt::Orientations FlowLayout::expandingDirections() const { return {}; }

bool FlowLayout::hasHeightForWidth() const { return true; }

int FlowLayout::heightForWidth(int width) const { return arrange(QRect(0, 0, width, 0), false); }

QSize FlowLayout::minimumSize() const {
    // As narrow as the widest item: anything wider than that just wraps.
    QSize size;
    for (const QLayoutItem* item : items_) size = size.expandedTo(item->minimumSize());

    const QMargins m = contentsMargins();
    return size + QSize(m.left() + m.right(), m.top() + m.bottom());
}

QSize FlowLayout::sizeHint() const { return minimumSize(); }

void FlowLayout::setGeometry(const QRect& rect) {
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

int FlowLayout::arrange(const QRect& rect, bool apply) const {
    const QRect area = rect.marginsRemoved(contentsMargins());
    int x = area.x();
    int y = area.y();
    int lineHeight = 0;

    // The line being filled, placed once it is complete: its width and height are known only then.
    QList<QPair<QLayoutItem*, QRect>> line;
    const auto place = [&] {
        if (!apply || line.isEmpty()) return;

        const int used = line.last().second.right() + 1 - area.x();
        const int shift = (lineAlignment_ & Qt::AlignRight) ? std::max(0, area.width() - used) : 0;
        for (auto& [item, r] : line) {
            const int down = (lineAlignment_ & Qt::AlignVCenter) ? (lineHeight - r.height()) / 2 : 0;
            item->setGeometry(r.translated(shift, down));
        }
        line.clear();
    };

    for (QLayoutItem* item : items_) {
        if (item->isEmpty()) continue;

        const QSize hint = item->sizeHint();

        // A new line when this one would run past the edge, unless it is the
        // first on its line: an item wider than the space still has to go somewhere.
        if (x > area.x() && x + hint.width() > area.right() + 1) {
            place();
            x = area.x();
            y += lineHeight + spacing_;
            lineHeight = 0;
        }

        line.append({ item, QRect(QPoint(x, y), QSize(std::min(hint.width(), area.width()), hint.height())) });
        x += hint.width() + spacing_;
        lineHeight = std::max(lineHeight, hint.height());
    }
    place();

    const QMargins m = contentsMargins();
    return y + lineHeight - rect.y() + m.bottom();
}
