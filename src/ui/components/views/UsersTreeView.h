/**
 * @file UsersTreeView.h
 * @brief The users tree in the sidebar, with its context menu.
 * @author SashexSRB
 */

#pragma once

#include <QList>
#include <QMetaObject>
#include <QTreeView>
#include "src/ui/components/models/ChannelViewersProxy.h"
#include "src/ui/components/models/UsersTreeModel.h"

/**
 * @class UsersTreeView
 * @brief Shows the roster grouped by role, or another place's members, and hides groups that are empty.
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

    /** @return The roster as the open channel shows it: what the view shows until setRowsModel() says otherwise. */
    QAbstractItemModel* rosterRows() const;

    /**
     * @brief Shows other rows, in UsersTreeModel's roles: a place's members (MemberSource::model()).
     * @param rows The rows; rosterRows() again for this server's roster.
     */
    void setRowsModel(QAbstractItemModel* rows);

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
     * @brief A member row was clicked.
     * @param index The row, in the users model.
     * @param rowRect Where the row is on screen, in global coordinates.
     */
    void memberClicked(const QModelIndex& index, const QRect& rowRect);

    /**
     * @brief A member row was right-clicked.
     * @param index The row, in the model shown.
     * @param globalPos Where its menu opens.
     */
    void memberMenuRequested(const QModelIndex& index, const QPoint& globalPos);

protected:
    /** @brief A new language names the groups again. */
    void changeEvent(QEvent* event) override;

    /** @brief A right click on a member row asks for their menu. */
    void contextMenuEvent(QContextMenuEvent* event) override;

private slots:
    /** @brief Hides the categories that have no users in them. */
    void refreshCategoryVisibility();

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

    /** @brief What a model other than the roster's tells of rows that came or went. */
    QList<QMetaObject::Connection> rowsWatch_;
};
