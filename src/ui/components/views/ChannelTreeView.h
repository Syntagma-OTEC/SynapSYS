/**
 * @file ChannelTreeView.h
 * @brief Tree view for server categories and their channels.
 * @author SashexSRB
 */

#pragma once

#include <QTreeView>

class QPainter;
class QStyleOptionViewItem;
class QModelIndex;

/**
 * @class ChannelTreeView
 * @brief Draws categories flush and indents the channels beneath them.
 */
class ChannelTreeView : public QTreeView {
public:
    /**
     * @brief Builds the tree view.
     * @param parent Parent widget.
     */
    explicit ChannelTreeView(QWidget* parent = nullptr);

protected:
    /**
     * @brief Draws one row, indented by its depth in the tree.
     * @param painter The painter to draw with.
     * @param options Style options for the row.
     * @param index The row being drawn.
     */
    void drawRow(QPainter* painter,
                 const QStyleOptionViewItem& options,
                 const QModelIndex& index) const override;
};