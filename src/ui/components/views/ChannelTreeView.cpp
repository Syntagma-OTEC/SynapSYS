#include "ChannelTreeView.h"
#include "UnreadBadge.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/models/ChannelTreeRoles.h"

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

void ChannelTreeView::setActiveChannelId(quint64 channelId) {
    if (activeChannelId_ == channelId) return;
    activeChannelId_ = channelId;
    viewport()->update();
}

void ChannelTreeView::setActiveThreadId(quint64 threadId) {
    if (activeThreadId_ == threadId) return;
    activeThreadId_ = threadId;
    viewport()->update();
}

void ChannelTreeView::setHighlightsCurrent(bool on) {
    highlightsCurrent_ = on;
    viewport()->update();
}

void ChannelTreeView::currentChanged(const QModelIndex& current, const QModelIndex& previous) {
    QTreeView::currentChanged(current, previous);
    if (highlightsCurrent_) viewport()->update();
}

bool ChannelTreeView::isActive(const QModelIndex& index) const {
    if (highlightsCurrent_) return index.isValid() && index == currentIndex();
    if (!index.parent().isValid()) return false;
    const QVariant id = index.data(PersistentIdRole);
    // A string while the server has yet to give it a number ("temp-..."),
    // which converts to 0 and so is never the open one.
    const quint64 value = id.userType() == QMetaType::QString ? id.toString().toULongLong() : id.toULongLong();
    const quint64 active = isThreadRow(index) ? activeThreadId_ : activeChannelId_;
    return active != 0 && value == active;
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
    // The view adds what its selection model says to this, and that is
    // always nothing here.
    if (isActive(index)) opt.state |= QStyle::State_Selected;

    QTreeView::drawRow(painter, opt, index);

    UnreadBadge::paint(painter, opt.rect, mentions, opt.font);
}