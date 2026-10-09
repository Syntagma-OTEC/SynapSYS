#include "UsersTreeView.h"

#include "src/ui/components/delegates/UsersItemDelegate.h"
#include "src/utils/AvatarCache.h"

UsersTreeView::UsersTreeView(QWidget* parent) : QTreeView(parent) {
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setIndentation(0);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::NoSelection);
    setMouseTracking(true);
    setItemDelegate(new UsersItemDelegate(this));

    // Animated avatars come from AvatarCache, decoded off the paint thread and played there.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, viewport(), [this](const QString&) { viewport()->update(); });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, viewport(), qOverload<>(&QWidget::update));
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
    expandAll();
}

void UsersTreeView::setViewers(const ChannelViewersProxy::Filter& filter) {
    if (!viewers_ || filter == viewers_->filter()) return;

    viewers_->setFilter(filter);
    refreshCategoryVisibility();
}

void UsersTreeView::refreshCategoryVisibility() {
    expandAll();

    // Counted as shown: a group with nobody here who can see the channel goes too.
    for (int i = 0; i < viewers_->rowCount(); ++i) {
        bool empty = viewers_->rowCount(viewers_->index(i, 0)) == 0;
        setRowHidden(i, QModelIndex(), empty);
    }
}
