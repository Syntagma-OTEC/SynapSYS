/**
 * @file MemberSource.h
 * @brief The people the members column lists: this server's roster (UiController's), or an open Plexus Hub's members
 *        by server (HubUiController's). MemberListController shows the open place's.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/components/elements/Members/MembersPanel.h"

#include <QAbstractItemModel>
#include <QObject>
#include <QPoint>
#include <QRect>

namespace synapsys::controller {

    /**
     * @class MemberSource
     * @brief One place's members: their rows, what the column says around them, and what a click on one does.
     */
    class MemberSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** @return The rows: groups at the top, members under them, in UsersTreeModel's roles. */
        virtual QAbstractItemModel* model() const = 0;

        /** @return The head, the foot and the facts around the rows; empty for the rows alone. */
        virtual MembersPanel::Frame frame() const { return {}; }

        /** @brief A member's row clicked: their card beside @p globalRow. */
        virtual void openCard(const QModelIndex& row, const QRect& globalRow) = 0;

        /** @brief A member's row right-clicked: their menu at @p globalPos. */
        virtual void openMenu(const QModelIndex& row, const QPoint& globalPos) = 0;

        /** @brief The foot's action pressed. */
        virtual void act() {}

    signals:
        /** @brief What frame() returns changed. */
        void frameChanged();
    };
}
