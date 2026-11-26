#include "ChannelTreeView.h"
#include "UnreadBadge.h"
#include "ChannelItemDelegate.h"
#include "ChannelTreeRoles.h"
#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"
#include "ModerationGlyphs.h"
#include "src/ui/base/PlainText.h"

#include <QCoreApplication>
#include <QHelpEvent>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOptionViewItem>
#include <QToolTip>

namespace {
    /** @brief How strong a muted row is drawn. */
    constexpr qreal kMutedOpacity = 0.5;

    /** @brief The crossed bell's edge. */
    constexpr int kMutedBell = 13;

    /** @brief A category's "+": its edge, and its glyph's. */
    constexpr int kCreateEdge = 18;
    constexpr int kCreateGlyph = 12;
}

ChannelTreeView::ChannelTreeView(QWidget* parent)
    : QTreeView(parent)
{
    setRootIsDecorated(false);
    setHeaderHidden(true);
    // The chosen row is drawn by the delegate, a fill with the accent down its edge (template.qss).
    setProperty("chosenMark", true);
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

void ChannelTreeView::setActiveRow(const QModelIndex& row) {
    rowMarks_ = true;
    if (row == QModelIndex(activeRow_)) return;
    activeRow_ = row;
    viewport()->update();
}

void ChannelTreeView::setFitsRows(bool on) {
    fitsRows_ = on;
    setVerticalScrollBarPolicy(on ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    setHorizontalScrollBarPolicy(on ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    if (!on) return;
    connect(this, &QTreeView::expanded, this, &ChannelTreeView::fitSoon, Qt::UniqueConnection);
    connect(this, &QTreeView::collapsed, this, &ChannelTreeView::fitSoon, Qt::UniqueConnection);
    if (model()) setModel(model());
    fitSoon();
}

void ChannelTreeView::setModel(QAbstractItemModel* rows) {
    for (const QMetaObject::Connection& c : std::as_const(fitWatch_)) disconnect(c);
    fitWatch_.clear();
    if (rows != model()) QTreeView::setModel(rows);
    if (!fitsRows_ || !rows) return;
    fitWatch_ << connect(rows, &QAbstractItemModel::rowsInserted, this, &ChannelTreeView::fitSoon)
              << connect(rows, &QAbstractItemModel::rowsRemoved, this, &ChannelTreeView::fitSoon)
              << connect(rows, &QAbstractItemModel::modelReset, this, &ChannelTreeView::fitSoon)
              << connect(rows, &QAbstractItemModel::layoutChanged, this, &ChannelTreeView::fitSoon)
              << connect(rows, &QAbstractItemModel::dataChanged, this, &ChannelTreeView::fitSoon);
}

void ChannelTreeView::fitSoon() {
    if (fitDue_) return;
    fitDue_ = true;
    QMetaObject::invokeMethod(this, &ChannelTreeView::fitRows, Qt::QueuedConnection);
}

void ChannelTreeView::fitRows() {
    fitDue_ = false;
    if (!fitsRows_) return;
    const QMargins m = contentsMargins();
    setFixedHeight(viewportSizeHint().height() + m.top() + m.bottom() + 2 * frameWidth());
}

void ChannelTreeView::setHighlightsCurrent(bool on) {
    highlightsCurrent_ = on;
    viewport()->update();
}

void ChannelTreeView::setCreateTest(std::function<bool(const QModelIndex&)> test) {
    createTest_ = std::move(test);
    viewport()->update();
}

bool ChannelTreeView::offersCreate(const QModelIndex& index) const {
    return createTest_ && index.isValid() && !index.parent().isValid() && createTest_(index);
}

QRect ChannelTreeView::createBox(const QRect& row) {
    return QRect(row.right() - 6 - kCreateEdge + 1, row.top() + (row.height() - kCreateEdge) / 2, kCreateEdge, kCreateEdge);
}

void ChannelTreeView::paintCreate(QPainter* painter, const QRect& box, bool lit) {
    const auto& theme = synapsys::theme::ThemeColors::instance();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(theme.color(lit ? QStringLiteral("border-hover") : QStringLiteral("border")));
    painter->drawRoundedRect(QRectF(box), 5, 5);
    // Drawn, not an icon scaled down: two whole-pixel strokes, exactly in the middle.
    const QPointF mid = QRectF(box).center();
    const qreal arm = kCreateGlyph / 2.0 - 1;
    painter->setPen(QPen(theme.color(QStringLiteral("text-bright")), 2, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(QPointF(mid.x() - arm, mid.y()), QPointF(mid.x() + arm, mid.y()));
    painter->drawLine(QPointF(mid.x(), mid.y() - arm), QPointF(mid.x(), mid.y() + arm));
    painter->restore();
}

QRect ChannelTreeView::createRect(const QModelIndex& category) const {
    return createBox(visualRect(category));
}

bool ChannelTreeView::showsCreate(const QModelIndex& category) const {
    return offersCreate(category) && category == QModelIndex(hovered_);
}

void ChannelTreeView::mousePressEvent(QMouseEvent* event) {
    const QModelIndex index = indexAt(event->position().toPoint());
    if (event->button() == Qt::LeftButton && offersCreate(index) && createRect(index).contains(event->position().toPoint())) {
        pressedCreate_ = index;
        event->accept();
        return;
    }
    QTreeView::mousePressEvent(event);
}

void ChannelTreeView::mouseReleaseEvent(QMouseEvent* event) {
    if (pressedCreate_.isValid()) {
        const QModelIndex category = pressedCreate_;
        pressedCreate_ = QPersistentModelIndex();
        event->accept();

        // Used only when let go over it, as a button is.
        const QRect plus = createRect(category);
        if (event->button() == Qt::LeftButton && plus.contains(event->position().toPoint()) && offersCreate(category))
            emit createRequested(category, QRect(viewport()->mapToGlobal(plus.topLeft()), plus.size()));
        return;
    }
    QTreeView::mouseReleaseEvent(event);
}

bool ChannelTreeView::viewportEvent(QEvent* event) {
    // The "+" says where the channel would go.
    if (event->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(event);
        const QModelIndex index = indexAt(help->pos());
        // A category's badge says whose it is, over the badge only (a hub's "Hosted on <host>").
        const QRect badge = index.isValid() && !index.parent().isValid() ? ChannelItemDelegate::categoryBadgeBox(visualRect(index), index) : QRect();
        if (!badge.isEmpty()) {
            const QString tip = index.data(CategoryBadgeTipRole).toString();
            if (badge.contains(help->pos()) && !tip.isEmpty())
                QToolTip::showText(help->globalPos(), synapsys::ui::plainToolTip(tip), viewport(), badge);
            else
                QToolTip::hideText();
            return true;
        }
        if (offersCreate(index) && createRect(index).contains(help->pos())) {
            QToolTip::showText(help->globalPos(),
                               synapsys::ui::plainToolTip(QCoreApplication::translate("ChannelTreeView", "tooltip.createChannelIn")
                                                              .arg(index.data(Qt::DisplayRole).toString())),
                               viewport(), createRect(index));
            return true;
        }
    }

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

        // Its "+" lights while the pointer is on it.
        if (now.isValid() && offersCreate(now)) viewport()->update(createRect(now));
    }

    return QTreeView::viewportEvent(event);
}

void ChannelTreeView::currentChanged(const QModelIndex& current, const QModelIndex& previous) {
    QTreeView::currentChanged(current, previous);
    if (highlightsCurrent_) viewport()->update();
}

bool ChannelTreeView::isActive(const QModelIndex& index) const {
    if (rowMarks_) return index.isValid() && index == QModelIndex(activeRow_);
    if (highlightsCurrent_) return index.isValid() && index == currentIndex();
    if (!index.parent().isValid()) return false;

    const QVariant id = index.data(PersistentIdRole);
    // A string while the server has yet to give it a number ("temp-..."),
    // which converts to 0 and so is never the open one.
    const quint64 value = id.userType() == QMetaType::QString ? id.toString().toULongLong() : id.toULongLong();
    const bool thread = isThreadRow(index);
    const quint64 active = thread ? activeThreadId_ : activeChannelId_;
    if (active == 0 || value != active) return false;

    // A channel with one of its threads open: only the thread is the one chosen.
    if (!thread && activeThreadId_ != 0) {
        for (int row = 0; row < model()->rowCount(index); ++row) {
            const QModelIndex child = model()->index(row, 0, index);
            const QVariant childId = child.data(PersistentIdRole);
            const quint64 threadId = childId.userType() == QMetaType::QString ? childId.toString().toULongLong() : childId.toULongLong();
            if (threadId == activeThreadId_) return false;
        }
    }
    return true;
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

    // Muted: the row at half strength; its mention count, if any, at full.
    const bool muted = mutedTest_ && mutedTest_(index);
    const qreal opacity = painter->opacity();
    if (muted) painter->setOpacity(opacity * kMutedOpacity);

    // A thread's row is drawn by its delegate alone: its connector to the channel, then a pill
    // that is lit, pointed at or chosen, where the view would light the whole width.
    if (isThreadRow(index)) {
        opt.state &= ~QStyle::State_MouseOver;
        if (index == QModelIndex(hovered_)) opt.state |= QStyle::State_MouseOver;
        itemDelegateForIndex(index)->paint(painter, opt, index);
        painter->setOpacity(opacity);
        UnreadBadge::paint(painter, opt.rect, mentions, opt.font);
        return;
    }

    QTreeView::drawRow(painter, opt, index);

    // A category's "+", while the row is pointed at; lit when the pointer is on the "+" itself.
    if (isCategory && showsCreate(index)) {
        painter->setOpacity(opacity);
        paintCreate(painter, createRect(index), createRect(index).contains(viewport()->mapFromGlobal(QCursor::pos())));
    }

    painter->setOpacity(opacity);
    UnreadBadge::paint(painter, opt.rect, mentions, opt.font);
    int right = opt.rect.right() - 8 - UnreadBadge::width(opt.rect, mentions, opt.font);

    // Slow mode and a lock, before the badge.
    const bool slow = !isCategory && index.data(ChannelSlowModeRole).toBool();
    const bool locked = !isCategory && index.data(ChannelLockedRole).toBool();
    if (slow || locked) {
        QColor faint = opt.palette.text().color();
        faint.setAlpha(150);
        const QColor danger = synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger"));
        right -= synapsys::ui::paintModerationMarks(painter, right, opt.rect.center().y(), slow, locked, faint,
                                                    danger.isValid() ? danger : faint, devicePixelRatioF());
    }

    // The crossed bell, last before the marks, as dim as the row.
    if (muted) {
        QColor ink = opt.palette.text().color();
        ink.setAlpha(150);
        painter->setOpacity(opacity * kMutedOpacity);
        painter->drawPixmap(right - kMutedBell, opt.rect.center().y() - kMutedBell / 2,
                            synapsys::ui::iconPixmap(u"mute", kMutedBell, ink, devicePixelRatioF()));
        painter->setOpacity(opacity);
    }
}