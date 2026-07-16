#include "ChannelTreeView.h"

#include <QPainter>
#include <QStyleOptionViewItem>

ChannelTreeView::ChannelTreeView(QWidget* parent)
    : QTreeView(parent)
{
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setUniformRowHeights(true);
}

void ChannelTreeView::drawRow(QPainter* painter,
                              const QStyleOptionViewItem& options,
                              const QModelIndex& index) const
{
    QStyleOptionViewItem opt = options;

    if (index.parent().isValid() && !index.parent().parent().isValid()) {
        opt.rect.adjust(10, 0, 0, 0);
    }

    QTreeView::drawRow(painter, opt, index);
}