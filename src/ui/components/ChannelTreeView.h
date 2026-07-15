/**
* @file ChannelTreeView.h
 * @brief Custom QTreeView for displaying server categories and channels.
 * @author SashexSRB
 *
 * ChannelTreeView customizes row drawing to visually indent channels under categories.
 * Categories appear at the top level with no indentation, and channels are slightly indented.
 */

#pragma once

#include <QTreeView>

/**
 * @class ChannelTreeView
 * @brief QTreeView subclass with custom row indentation for categories and channels.
 *
 * Top-level items (categories) are drawn flush, while child items (channels) are indented
 * by 10 pixels. This provides a clear hierarchical display in server channel management dialogs.
 */
class ChannelTreeView : public QTreeView {
public:
    /**
     * @brief Constructs the tree view.
     * @param parent Optional parent widget.
     */
    ChannelTreeView(QWidget* parent = nullptr): QTreeView(parent) {
        setRootIsDecorated(false);
        setHeaderHidden(true);
        setUniformRowHeights(true);
    }

protected:
    /**
     * @brief Custom row drawing to control indentation per hierarchy level.
     * @param painter Painter used to draw the row.
     * @param options Style options for the row.
     * @param index Model index of the row being drawn.
     */
    void drawRow(QPainter* painter, const QStyleOptionViewItem& options, const QModelIndex& index) const override {
        QStyleOptionViewItem opt = options;

        if (index.parent().isValid() && !index.parent().parent().isValid()) {
            opt.rect.adjust(10, 0, 0, 0);
        }

        QTreeView::drawRow(painter,opt,index);
    }
};