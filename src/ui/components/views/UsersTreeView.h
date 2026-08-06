#pragma once

#include <QTreeView>
#include "src/ui/components/models/UsersTreeModel.h"

class UsersTreeView : public QTreeView {
    Q_OBJECT
public:
    explicit UsersTreeView(QWidget* parent = nullptr);

    void setUsersModel(UsersTreeModel* model);

signals:
    void startDmRequested(const QString& userId, const QString& username);

private slots:
    void refreshCategoryVisibility();
    void onContextMenuRequested(const QPoint& pos);

private:
    UsersTreeModel* model_ = nullptr;
};