#include "ChannelLayoutView.h"

#include "src/theme/ThemeColors.h"

#include <QApplication>
#include <QDrag>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>

namespace {
    /** @brief What a drag from this view carries: nothing but its own kind. */
    const QString kMimeType = QStringLiteral("application/x-synapsys-channel-layout");

    /** @brief How far channels are set in, for a line among them. */
    constexpr int kChannelInset = 14;
}

ChannelLayoutView::ChannelLayoutView(QWidget* parent) : ChannelTreeView(parent) {
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setAutoScroll(true);
    setDropIndicatorShown(false);
}

void ChannelLayoutView::mousePressEvent(QMouseEvent* event) {
    ChannelTreeView::mousePressEvent(event);
    pressed_ = event->button() == Qt::LeftButton ? QPersistentModelIndex(indexAt(event->position().toPoint()))
                                                 : QPersistentModelIndex();
    pressPos_ = event->position().toPoint();
}

void ChannelLayoutView::mouseMoveEvent(QMouseEvent* event) {
    if (pressed_.isValid() && check_ && (event->buttons() & Qt::LeftButton)
        && (event->position().toPoint() - pressPos_).manhattanLength() >= QApplication::startDragDistance()) {
        dragPressed();
        return;
    }
    ChannelTreeView::mouseMoveEvent(event);
}

void ChannelLayoutView::dragPressed() {
    dragged_ = pressed_;
    pressed_ = QPersistentModelIndex();

    auto* drag = new QDrag(this);
    auto* mime = new QMimeData;
    mime->setData(kMimeType, QByteArray());
    drag->setMimeData(mime);
    // The row itself follows the pointer.
    const QRect row = visualRect(dragged_);
    drag->setPixmap(viewport()->grab(row));
    drag->setHotSpot(pressPos_ - row.topLeft());
    dropped_ = {};
    drag->exec(Qt::MoveAction);

    // Asked for once the drag is over, not from inside it: the move changes
    // the model, and the drag is still running while the drop is handled.
    const QPersistentModelIndex item = dragged_;
    const Target dropped = dropped_;
    dragged_ = QPersistentModelIndex();
    dropped_ = {};
    target_ = {};
    stopAutoScroll();
    viewport()->update();
    if (item.isValid() && dropped.isValid())
        emit moveRequested(item, dropped.parent, dropped.row);
}

void ChannelLayoutView::dragEnterEvent(QDragEnterEvent* event) {
    // Only a drag of this view's own rows, never something from elsewhere.
    if (event->source() == this && dragged_.isValid() && event->mimeData()->hasFormat(kMimeType)) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void ChannelLayoutView::dragMoveEvent(QDragMoveEvent* event) {
    if (event->source() != this || !dragged_.isValid()) {
        event->ignore();
        return;
    }
    const QPoint pos = event->position().toPoint();
    target_ = targetAt(dragged_, pos);
    if (target_.isValid()) {
        event->setDropAction(Qt::MoveAction);
        event->accept();
    } else {
        event->ignore();
    }
    // Near the top or bottom, the tree scrolls to reach what is out of sight.
    const int margin = autoScrollMargin();
    if (pos.y() < margin || pos.y() > viewport()->height() - margin) startAutoScroll();
    viewport()->update();
}

void ChannelLayoutView::dragLeaveEvent(QDragLeaveEvent* event) {
    target_ = {};
    stopAutoScroll();
    viewport()->update();
    event->accept();
}

void ChannelLayoutView::dropEvent(QDropEvent* event) {
    const Target target = dragged_.isValid() && event->source() == this
                              ? targetAt(dragged_, event->position().toPoint()) : Target{};
    target_ = {};
    stopAutoScroll();
    viewport()->update();
    if (!target.isValid()) {
        event->ignore();
        return;
    }
    event->setDropAction(Qt::MoveAction);
    event->accept();
    // Asked for, not made: the model is the section's, and so is the say.
    dropped_ = target;
}

ChannelLayoutView::Target ChannelLayoutView::targetAt(const QModelIndex& item, const QPoint& pos) const {
    QAbstractItemModel* m = model();
    if (!m || !item.isValid() || item.model() != m) return {};
    const QModelIndex over = indexAt(pos);
    const bool upperHalf = over.isValid() && pos.y() < visualRect(over).center().y();
    const bool overCategory = over.isValid() && !over.parent().isValid();

    Target target;
    if (!item.parent().isValid()) {
        // A category, among the categories.
        if (!over.isValid()) target.row = m->rowCount();
        else if (overCategory) target.row = over.row() + (upperHalf ? 0 : 1);
        else target.row = over.parent().row() + 1;
    } else if (!over.isValid()) {
        // A channel below everything goes to the end of the last category.
        if (m->rowCount() == 0) return {};
        target.parent = m->index(m->rowCount() - 1, 0);
        target.row = m->rowCount(target.parent);
    } else if (overCategory) {
        // The upper half of a category is the end of the one above it.
        if (upperHalf && over.row() > 0) {
            target.parent = m->index(over.row() - 1, 0);
            target.row = m->rowCount(target.parent);
        } else {
            target.parent = over;
            target.row = 0;
        }
    } else {
        target.parent = over.parent();
        target.row = over.row() + (upperHalf ? 0 : 1);
    }

    if (check_ && !check_(item, target.parent)) return {};
    return target;
}

QRect ChannelLayoutView::lastRowOf(const QModelIndex& index) const {
    const int children = model()->rowCount(index);
    if (children > 0 && isExpanded(index)) return visualRect(model()->index(children - 1, 0, index));
    return visualRect(index);
}

QRect ChannelLayoutView::lineFor(const Target& target) const {
    QAbstractItemModel* m = model();
    const int width = viewport()->width();
    int y = 0;
    int x = 0;
    if (!target.parent.isValid()) {
        if (target.row < m->rowCount()) y = visualRect(m->index(target.row, 0)).top();
        else if (m->rowCount() > 0) y = lastRowOf(m->index(m->rowCount() - 1, 0)).bottom() + 1;
    } else {
        const QModelIndex category = target.parent;
        const int children = m->rowCount(category);
        x = kChannelInset;
        if (isExpanded(category) && target.row < children) y = visualRect(m->index(target.row, 0, category)).top();
        else y = lastRowOf(category).bottom() + 1;
    }
    return QRect(x + 4, y - 1, width - x - 8, 2);
}

void ChannelLayoutView::paintEvent(QPaintEvent* event) {
    ChannelTreeView::paintEvent(event);
    if (!target_.isValid() || !model()) return;

    QPainter painter(viewport());
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(synapsys::theme::ThemeColors::instance().color("accent"));
    const QRect line = lineFor(target_);
    painter.drawRoundedRect(line, 1, 1);
    // A dot where the line starts, so it reads as a place and not a border.
    painter.drawEllipse(QPoint(line.left(), line.center().y()), 3, 3);
}
