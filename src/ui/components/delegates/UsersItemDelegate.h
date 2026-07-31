#pragma once

#include <QStyledItemDelegate>
#include <QHash>
#include <QPixmap>
#include "src/ui/components/models/UsersTreeModel.h"

class UsersItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit UsersItemDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    mutable QHash<QString, QPixmap> avatarCache_;

    QPixmap avatarFor(const QModelIndex& index, int diameter) const;
    QColor statusColor(const QModelIndex& index) const;
};