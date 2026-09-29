#include "ChannelTreeView.h"
#include "UnreadBadge.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"

#include <QPainter>
#include <QStyleOptionViewItem>

ChannelTreeView::ChannelTreeView(QWidget* parent)
    : QTreeView(parent)
{
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setIndentation(0);
    setExpandsOnDoubleClick(false);
    setItemDelegate(new ChannelItemDelegate(this));

    connect(this, &QTreeView::clicked, this, [this](const QModelIndex& index) {
        if (!index.parent().isValid()) // category row
            setExpanded(index, !isExpanded(index));
    });
}

void ChannelTreeView::drawRow(QPainter* painter,
                              const QStyleOptionViewItem& options,
                              const QModelIndex& index) const
{
    QStyleOptionViewItem opt = options;

    const bool isCategory = !index.parent().isValid();
    const int  mentions   = isCategory ? 0 : index.data(UnreadBadge::ChannelMentionCountRole).toInt();
    const bool unread     = !isCategory && (mentions > 0 || index.data(UnreadBadge::ChannelUnreadRole).toBool());

    if (isCategory || unread) {
        opt.font.setBold(true);
        opt.fontMetrics = QFontMetrics(opt.font);
    }

    QTreeView::drawRow(painter, opt, index);

    UnreadBadge::paint(painter, opt.rect, mentions, opt.font);
}