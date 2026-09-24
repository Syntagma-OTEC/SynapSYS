/**
 * @file UiMessageView.h
 * @brief List view that re-measures its items whenever it is resized.
 * @author SashexSRB
 */

#pragma once

#include <QListView>

/**
 * @class UiMessageView
 * @brief Forces a relayout on resize, so wrapped message heights stay correct.
 */
class UiMessageView : public QListView {
    Q_OBJECT
public:
    using QListView::QListView;
protected:
    /**
     * @brief Re-measures every item after the view changes width.
     * @param event The resize event.
     */
    void resizeEvent(QResizeEvent* event) override;
};
