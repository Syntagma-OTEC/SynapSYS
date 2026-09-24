/**
 * @file UsersTreeView.h
 * @brief The users tree in the sidebar, with its context menu.
 * @author SashexSRB
 */

#pragma once

#include <QTreeView>
#include "src/ui/components/models/UsersTreeModel.h"

/**
 * @class UsersTreeView
 * @brief Shows the roster grouped by role and hides categories that are empty.
 */
class UsersTreeView : public QTreeView {
    Q_OBJECT
public:
    /**
     * @brief Builds the view without a model.
     * @param parent Parent widget.
     */
    explicit UsersTreeView(QWidget* parent = nullptr);

    /**
     * @brief Attaches the model and follows its rebuilds.
     * @param model The roster to show.
     */
    void setUsersModel(UsersTreeModel* model);

signals:
    /**
     * @brief The user asked to start a direct message.
     * @param userId The peer to message.
     * @param username Their display name.
     */
    void startDmRequested(const QString& userId, const QString& username);

private slots:
    /** @brief Hides the categories that have no users in them. */
    void refreshCategoryVisibility();

    /**
     * @brief Builds and shows the context menu for the row under the cursor.
     * @param pos Where the menu was asked for, in view coordinates.
     */
    void onContextMenuRequested(const QPoint& pos);

private:
    /** @brief The roster being shown, null until setUsersModel(). */
    UsersTreeModel* model_ = nullptr;
};
