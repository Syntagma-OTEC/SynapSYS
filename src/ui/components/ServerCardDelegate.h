/**
 * @file ServerCardDelegate.h
 * @brief Renders each saved server as a card: circular icon on the left, name on the right.
 * @author SashexSRB
 */
#pragma once

#include <QStyledItemDelegate>

class ServerCardDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
};