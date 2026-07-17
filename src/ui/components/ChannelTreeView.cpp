#include "ChannelTreeView.h"

#include <QPainter>
#include <QStyleOptionViewItem>

ChannelTreeView::ChannelTreeView(QWidget* parent)
    : QTreeView(parent)
{
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setIndentation(0);
}

void ChannelTreeView::drawRow(QPainter* painter,
                              const QStyleOptionViewItem& options,
                              const QModelIndex& index) const
{
    QStyleOptionViewItem opt = options;

    if (!index.parent().isValid()) {
        opt.font.setBold(true);
        opt.fontMetrics = QFontMetrics(opt.font);
    }

    QTreeView::drawRow(painter, opt, index);
}