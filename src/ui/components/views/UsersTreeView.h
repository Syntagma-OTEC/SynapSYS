/**
 * @file UsersTreeView.h
 * @brief The users tree in the sidebar, with its context menu.
 * @author SashexSRB
 */

#pragma once

#include <QTreeView>
#include "src/ui/components/models/ChannelViewersProxy.h"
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

    /**
     * @brief Lists only the members who can see the open channel.
     * @param filter Who they are; Mode::All for everyone.
     */
    void setViewers(const ChannelViewersProxy::Filter& filter);

    /**
     * @brief Marks the member whose card is open from this list, as a chosen row.
     * @param userId The member; 0 for none.
     */
    void setChosenUserId(quint64 userId);

    /** @return The member marked as chosen; 0 for none. */
    quint64 chosenUserId() const { return chosenUserId_; }

signals:
    /**
     * @brief The user asked to start a direct message.
     * @param userId The peer to message.
     * @param username Their display name.
     */
    /**
     * @brief A member row was clicked.
     * @param index The row, in the users model.
     * @param rowRect Where the row is on screen, in global coordinates.
     */
    void memberClicked(const QModelIndex& index, const QRect& rowRect);

protected:
    /** @brief A new language names the groups again. */
    void changeEvent(QEvent* event) override;

private slots:
    /** @brief Hides the categories that have no users in them. */
    void refreshCategoryVisibility();

    /**
     * @brief Builds and shows the context menu for the row under the cursor.
     * @param pos Where the menu was asked for, in view coordinates.
     */

private:
    /**
     * @brief Draws again the rows in view whose picture is one of these.
     * @param keys Avatar keys, the hashes the rows name their pictures by.
     */
    void updateRowsShowing(const QSet<QString>& keys);

    /** @brief The roster being shown, null until setUsersModel(). */
    UsersTreeModel* model_ = nullptr;

    /** @brief The roster as the open channel shows it; what the view shows. */
    ChannelViewersProxy* viewers_ = nullptr;

    /** @brief The member whose card is open from here. */
    quint64 chosenUserId_ = 0;
};
