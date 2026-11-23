/**
 * @file ServerCardDelegate.h
 * @brief Renders each saved server as a card: circular icon on the left, name on the right.
 * @author SashexSRB
 */
#pragma once

#include <QStyledItemDelegate>

/**
 * @class ServerCardDelegate
 * @brief Draws one saved server in the server rail.
 */
class ServerCardDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    /**
     * @brief Paints one server card.
     * @param painter The painter to draw with.
     * @param option Style options for the row.
     * @param index The row being drawn.
     */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /**
     * @brief The height and width one card needs.
     * @param option Style options for the row.
     * @param index The row being measured.
     * @return The suggested size.
     */
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};
