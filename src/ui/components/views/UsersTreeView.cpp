#include "src/ui/components/views/UsersTreeView.h"
#include "src/ui/components/delegates/UsersItemDelegate.h"

UsersTreeView::UsersTreeView(QWidget* parent) : QTreeView(parent) {
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setIndentation(0);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::NoSelection);
    setMouseTracking(true);
    setItemDelegate(new UsersItemDelegate(this));
    setExpandsOnDoubleClick(false);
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