#include "ChannelTreeView.h"
#include "UnreadBadge.h"
#include "src/ui/components/delegates/ChannelItemDelegate.h"
#include "src/ui/components/models/ChannelTreeRoles.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/ModerationGlyphs.h"

#include <QHoverEvent>
#include <QPainter>
#include <QStyleOptionViewItem>

ChannelTreeView::ChannelTreeView(QWidget* parent)
    : QTreeView(parent)
{
    setRootIsDecorated(false);
    setHeaderHidden(true);
    // A category's row is shorter than a channel's: rows are measured each.
    setUniformRowHeights(false);
    setIndentation(0);
    setExpandsOnDoubleClick(false);
    setItemDelegate(new ChannelItemDelegate(this));

    // A category's row folds and unfolds its channels: on a click, or a double-click where set.
    const auto fold = [this](const QModelIndex& index) {
        if (!index.parent().isValid()) setExpanded(index, !isExpanded(index));
    };
    connect(this, &QTreeView::clicked, this, [this, fold](const QModelIndex& index) { if (!foldsOnDoubleClick_) fold(index); });
    connect(this, &QTreeView::doubleClicked, this, [this, fold](const QModelIndex& index) { if (foldsOnDoubleClick_) fold(index); });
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

bool ChannelTreeView::viewportEvent(QEvent* event) {
    if (event->type() == QEvent::HoverMove || event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverLeave) {
        const QModelIndex now = event->type() == QEvent::HoverLeave
            ? QModelIndex() : indexAt(static_cast<QHoverEvent*>(event)->position().toPoint());

        if (now != QModelIndex(hovered_)) {
            // A thread's row is only its own pill: both rows it moved between are drawn again.
            const QModelIndex was = hovered_;
            hovered_ = now;
            if (was.isValid()) viewport()->update(visualRect(was));
            if (now.isValid()) viewport()->update(visualRect(now));
        }
    }

    return QTreeView::viewportEvent(event);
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

    // A thread's row is drawn by its delegate alone: its connector to the channel, then a pill
    // that is lit, pointed at or chosen, where the view would light the whole width.
    if (isThreadRow(index)) {
        opt.state &= ~QStyle::State_MouseOver;
        if (index == QModelIndex(hovered_)) opt.state |= QStyle::State_MouseOver;
        itemDelegateForIndex(index)->paint(painter, opt, index);
        UnreadBadge::paint(painter, opt.rect, mentions, opt.font);
        return;
    }

    QTreeView::drawRow(painter, opt, index);

    UnreadBadge::paint(painter, opt.rect, mentions, opt.font);

    // Slow mode and a lock, before the badge.
    const bool slow = !isCategory && index.data(ChannelSlowModeRole).toBool();
    const bool locked = !isCategory && index.data(ChannelLockedRole).toBool();
    if (slow || locked) {
        QColor muted = opt.palette.text().color();
        muted.setAlpha(150);
        const QColor danger = synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger"));
        synapsys::ui::paintModerationMarks(painter, opt.rect.right() - 8 - UnreadBadge::width(opt.rect, mentions, opt.font),
                                           opt.rect.center().y(), slow, locked, muted, danger.isValid() ? danger : muted,
                                           devicePixelRatioF());
    }
}