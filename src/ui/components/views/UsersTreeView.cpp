#include "UsersTreeView.h"

#include "src/ui/components/delegates/UsersItemDelegate.h"
#include "src/utils/AvatarCache.h"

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

void UsersTreeView::setChosenUserId(quint64 userId) {
    if (chosenUserId_ == userId) return;
    chosenUserId_ = userId;
    viewport()->update();
}

void UsersTreeView::changeEvent(QEvent* event) {
    QTreeView::changeEvent(event);
    if (event->type() == QEvent::LanguageChange && model_) model_->retranslate();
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
    if (!viewers_) return;

    // Counted as shown: a group with nobody here who can see the channel goes
    // too. Only what differs is set: each call lays the tree out again.
    for (int i = 0; i < viewers_->rowCount(); ++i) {
        const QModelIndex group = viewers_->index(i, 0);
        const bool empty = viewers_->rowCount(group) == 0;
        if (isRowHidden(i, QModelIndex()) != empty) setRowHidden(i, QModelIndex(), empty);
        if (!isExpanded(group)) expand(group);
    }
}
