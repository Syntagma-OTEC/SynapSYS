#include "UsersTreeView.h"

#include "src/ui/components/delegates/UsersItemDelegate.h"
#include "src/utils/AvatarCache.h"

#include <QContextMenuEvent>
#include <QEvent>

UsersTreeView::UsersTreeView(QWidget* parent) : QTreeView(parent) {
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setIndentation(0);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::NoSelection);
    setMouseTracking(true);
    setItemDelegate(new UsersItemDelegate(this));

    // Animated avatars come from AvatarCache, decoded off the paint thread and
    // played there; only the rows showing the picture that changed are drawn again.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, viewport(), [this](const QString& key) {
        updateRowsShowing({ key });
    });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvancedFor, viewport(), [this](const QSet<QString>& keys) {
        updateRowsShowing(keys);
    });
    setExpandsOnDoubleClick(false);

    // A click on a member opens their card; the categories only fold.
    connect(this, &QAbstractItemView::clicked, this, [this](const QModelIndex& idx) {
        if (!idx.isValid() || !idx.parent().isValid()) return;

        const QRect row = visualRect(idx);
        emit memberClicked(idx, QRect(viewport()->mapToGlobal(row.topLeft()), row.size()));
    });
}

void UsersTreeView::setUsersModel(UsersTreeModel* model) {
    model_ = model;

    // Shown through the open channel's viewers; everyone until it is known.
    viewers_ = new ChannelViewersProxy(this);
    viewers_->setSourceModel(model_);
    setModel(viewers_);

    connect(model_, &UsersTreeModel::treeRebuilt, this, &UsersTreeView::refreshCategoryVisibility);
    // A member joining, leaving or moving can fill a group or leave it empty.
    connect(model_, &UsersTreeModel::membersChanged, this, &UsersTreeView::refreshCategoryVisibility);
    expandAll();
}

QAbstractItemModel* UsersTreeView::rosterRows() const {
    return viewers_;
}

void UsersTreeView::setRowsModel(QAbstractItemModel* rows) {
    if (!rows || rows == model()) return;

    for (const QMetaObject::Connection& c : std::as_const(rowsWatch_)) disconnect(c);
    rowsWatch_.clear();
    setModel(rows);

    // The roster's own signals keep its groups shown or hidden; another model's rows coming and going do.
    if (rows != viewers_) {
        rowsWatch_ << connect(rows, &QAbstractItemModel::modelReset, this, &UsersTreeView::refreshCategoryVisibility)
                   << connect(rows, &QAbstractItemModel::rowsInserted, this, &UsersTreeView::refreshCategoryVisibility)
                   << connect(rows, &QAbstractItemModel::rowsRemoved, this, &UsersTreeView::refreshCategoryVisibility);
    }
    expandAll();
    refreshCategoryVisibility();
}

void UsersTreeView::setChosenUserId(quint64 userId) {
    if (chosenUserId_ == userId) return;
    chosenUserId_ = userId;
    viewport()->update();
}

void UsersTreeView::changeEvent(QEvent* event) {
    QTreeView::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && model_) model_->retranslate();
}

void UsersTreeView::contextMenuEvent(QContextMenuEvent* event) {
    const QModelIndex row = indexAt(event->pos());
    if (row.isValid() && row.parent().isValid()) emit memberMenuRequested(row, viewport()->mapToGlobal(event->pos()));
    event->accept();
}

void UsersTreeView::updateRowsShowing(const QSet<QString>& keys) {
    if (keys.isEmpty() || !isVisible()) return;

    // The rows in view only, top to bottom.
    const QRect area = viewport()->rect();
    for (QModelIndex row = indexAt(area.topLeft()); row.isValid(); row = indexBelow(row)) {
        const QRect at = visualRect(row);
        if (at.top() > area.bottom()) break;
        if (row.parent().isValid() && keys.contains(row.data(UsersTreeModel::AvatarHashRole).toString()))
            viewport()->update(at);
    }
}

void UsersTreeView::setViewers(const ChannelViewersProxy::Filter& filter) {
    if (!viewers_ || filter == viewers_->filter()) return;

    viewers_->setFilter(filter);
    refreshCategoryVisibility();
}

void UsersTreeView::refreshCategoryVisibility() {
    const QAbstractItemModel* rows = model();
    if (!rows) return;

    // Counted as shown: a group with nobody here who can see the channel goes
    // too. Only what differs is set: each call lays the tree out again.
    for (int i = 0; i < rows->rowCount(); ++i) {
        const QModelIndex group = rows->index(i, 0);
        const bool empty = rows->rowCount(group) == 0;
        if (isRowHidden(i, QModelIndex()) != empty) setRowHidden(i, QModelIndex(), empty);
        if (!isExpanded(group)) expand(group);
    }
}
