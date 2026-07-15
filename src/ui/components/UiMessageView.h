/**
* @file UiMessageView.h
 * @brief Custom QListView that ensures items recalc their size on resize.
 * @author SashexSRB
 */

#pragma once

#include <QListView>

/**
 * @class UiMessageView
 * @brief A QListView subclass that triggers layout recalculation when resized.
 *
 * This is useful for dynamically sized message items, ensuring
 * that the delegate's sizeHint is applied correctly when the view resizes.
 */
class UiMessageView : public QListView {
    Q_OBJECT
public:
    /**
    * @brief Inherit constructors from QListView.
    */
    using QListView::QListView;
protected:
    /**
     * @brief Reimplemented resize event handler.
     *
     * Forces the view to recalculate the layout of all items,
     * ensuring that dynamic size hints (e.g., message height) are applied.
     *
     * @param event Pointer to the resize event.
     */
    void resizeEvent(QResizeEvent* event) override;
};
