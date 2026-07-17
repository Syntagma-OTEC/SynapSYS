#pragma once

#include <QTreeView>
#include "../../model/qt/UsersTreeModel.h"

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