/**
 * @file MemberItemDelegate.h
 * @brief Paints one member of the manage-users list as a card.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Role.h"
#include "src/ui/base/rows/PresenceAvatar.h"
#include "src/ui/base/rows/RowDelegate.h"

/**
 * @class MemberItemDelegate
 * @brief Avatar with a presence dot, name, status, and a role pill.
 */
class MemberItemDelegate : public synapsys::ui::RowDelegate {
    Q_OBJECT
public:
    /**
     * @brief Builds the delegate.
     * @param currentUserId The acting account, marked "(you)".
     * @param parent Qt parent object.
     */
    MemberItemDelegate(qint64 currentUserId, QObject* parent = nullptr);

    /**
     * @brief Every card is the same height.
     * @param option Style options for the row.
     * @param index The member.
     * @return The size.
     */
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /**
     * @brief The name of a role as a pill shows it.
     * @param role The role.
     * @return The role's name, translated for the built-in @everyone.
     */
    static QString roleName(const synapsys::model::RoleDef& role);

    /** @return A member's mark in the server's lists: banned, online, else the grey not-connected ring. */
    static PresenceAvatar::Mark markOf(bool banned, bool online);

protected:
    void paintRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    /** @brief The acting account. */
    qint64 currentUserId_;
};
