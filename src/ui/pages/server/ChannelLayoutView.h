/**
 * @file ChannelLayoutView.h
 * @brief The channel tree of the server settings, arranged by dragging.
 * @author SashexSRB
 *
 * A category is dragged among the categories and a channel among the
 * channels, into another category as well. While an item is dragged, a line
 * shows where it would land. The view only says where; the section it
 * belongs to decides whether a move is allowed and makes it.
 */

#pragma once

#include "src/ui/components/views/ChannelTreeView.h"

#include <QPersistentModelIndex>
#include <QPoint>

#include <functional>

/**
 * @class ChannelLayoutView
 * @brief A ChannelTreeView whose categories and channels can be dragged into a new order.
 */
class ChannelLayoutView : public ChannelTreeView {
    Q_OBJECT
public:
    /**
     * @struct Target
     * @brief Where a dragged item would land.
     */
    struct Target {
        QPersistentModelIndex parent; ///< The category for a channel; invalid for a category.
        int row = -1;                 ///< Its place there, counted before the item leaves where it was.

        /** @return Whether there is anywhere to land. */
        bool isValid() const { return row >= 0; }
    };

    /**
     * @brief Decides whether an item may land under a parent.
     *
     * Given the item and the parent it would land under. Called while the
     * drag moves, so that a refused place is not offered at all.
     */
    using MoveCheck = std::function<bool(const QModelIndex& item, const QModelIndex& parent)>;

    /**
     * @brief Builds the view, with nothing draggable until a check is set.
     * @param parent Parent widget.
     */
    explicit ChannelLayoutView(QWidget* parent = nullptr);

    /**
     * @brief Sets what decides where an item may go.
     * @param check The check; without one, nothing is dragged.
     */
    void setMoveCheck(MoveCheck check) { check_ = std::move(check); }

    /**
     * @brief Where an item dropped at a point would land.
     *
     * A channel goes before or after the channel it is over, by which half
     * of the row; over a category, at the top of it, or at the end of the
     * category above when over its upper half; below everything, at the end
     * of the last category. A category goes before or after the category it
     * is over, and after the category whose channel it is over.
     *
     * @param item The item being dragged.
     * @param pos The point, in viewport coordinates.
     * @return The place, invalid when there is none or the check refuses it.
     */
    Target targetAt(const QModelIndex& item, const QPoint& pos) const;

signals:
    /**
     * @brief An item was dropped somewhere it may go.
     * @param item The item.
     * @param parent The category for a channel; invalid for a category.
     * @param row Its place there, counted before it leaves where it was.
     */
    void moveRequested(const QModelIndex& item, const QModelIndex& parent, int row);

protected:
    /** @brief Remembers the row a drag would start from. */
    void mousePressEvent(QMouseEvent* event) override;

    /** @brief Starts a drag once the mouse has moved far enough from where it was pressed. */
    void mouseMoveEvent(QMouseEvent* event) override;

    /** @brief Takes only the drags this view started. */
    void dragEnterEvent(QDragEnterEvent* event) override;

    /** @brief Works out where the item would land, and shows it. */
    void dragMoveEvent(QDragMoveEvent* event) override;

    /** @brief Hides the line once the drag leaves. */
    void dragLeaveEvent(QDragLeaveEvent* event) override;

    /** @brief Asks for the move, if there is somewhere to land. */
    void dropEvent(QDropEvent* event) override;

    /** @brief Draws the tree, then the line where the dragged item would land. */
    void paintEvent(QPaintEvent* event) override;

private:
    /** @brief Drags the row pressed, until it is dropped or the drag is given up. */
    void dragPressed();

    /**
     * @brief The line across the tree that marks a place.
     * @param target The place.
     * @return The line's rectangle, in viewport coordinates.
     */
    QRect lineFor(const Target& target) const;

    /**
     * @brief The lowest row shown of an item, itself or its last child when open.
     * @param index The item.
     * @return Its rectangle.
     */
    QRect lastRowOf(const QModelIndex& index) const;

    /** @brief What decides where an item may go. */
    MoveCheck check_;

    /** @brief The row pressed, and where. */
    QPersistentModelIndex pressed_;
    QPoint pressPos_;

    /** @brief The item being dragged; invalid when there is no drag. */
    QPersistentModelIndex dragged_;

    /** @brief Where it would land now. */
    Target target_;

    /** @brief Where it was dropped, asked for once the drag is over. */
    Target dropped_;
};
