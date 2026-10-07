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
    setModel(model_);
    connect(model_, &UsersTreeModel::treeRebuilt, this, &UsersTreeView::refreshCategoryVisibility);
    expandAll();
}

void UsersTreeView::refreshCategoryVisibility() {
    expandAll();
    for (int i = 0; i < model_->rowCount(); ++i) {
        bool empty = model_->rowCount(model_->index(i, 0)) == 0;
        setRowHidden(i, QModelIndex(), empty);
    }
}
