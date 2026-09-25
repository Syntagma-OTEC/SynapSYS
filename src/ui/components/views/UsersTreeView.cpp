#include "UsersTreeView.h"

#include <QMenu>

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

    setContextMenuPolicy(Qt::CustomContextMenu);
    connect(this, &QTreeView::customContextMenuRequested, this, &UsersTreeView::onContextMenuRequested);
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

void UsersTreeView::onContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = indexAt(pos);
    if (!idx.isValid() || !idx.parent().isValid()) return; // category row, not a user

    const qint64 userId = idx.data(UsersTreeModel::UserIdRole).toLongLong();
    const QString username  = idx.data(UsersTreeModel::UsernameRole).toString();
    if (userId <= 0) return; // roster entry hasn't got an accountId yet, nothing to do

    QMenu menu(this);
    QAction* dmAction = menu.addAction(tr("contextAction.sendDirectMessage.text"));

    QAction* chosen = menu.exec(viewport()->mapToGlobal(pos));
    if (chosen == dmAction) {
        emit startDmRequested(QString::number(userId), username);
    }
}