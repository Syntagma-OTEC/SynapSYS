#pragma once

#include <QTreeView>
#include "src/ui/components/models/UsersTreeModel.h"

class UsersTreeView : public QTreeView {
    Q_OBJECT
public:
    explicit UsersTreeView(QWidget* parent = nullptr);

    void setUsersModel(UsersTreeModel* model);

private slots:
    void refreshCategoryVisibility();

private:
    UsersTreeModel* model_ = nullptr;
};