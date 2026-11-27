/**
 * @file UsersItemDelegate.h
 * @brief Paints one roster row: avatar, name and status.
 * @author SashexSRB
 */

#pragma once

#include "UsersTreeModel.h"
#include "src/ui/base/rows/PersonRowDelegate.h"
#include "src/ui/base/rows/PresenceAvatar.h"

#include <QHash>
#include <QPixmap>

/** @brief Draws the roster tree: group headings, and members with masked avatars, presence and status. */
class UsersItemDelegate : public synapsys::ui::PersonRowDelegate {
    Q_OBJECT
public:
    /** @brief Builds the delegate. */
    explicit UsersItemDelegate(QObject* parent = nullptr) : PersonRowDelegate(parent) {}

    /** @brief A group's heading as it is, a member's row on its ground. */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /** @brief A heading's height, or a member row's. */
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    static constexpr int kAvatar = kPicture; ///< A member's picture.

protected:
    /** @brief The member whose card is open. */
    bool chosenAt(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /** @brief Toward the chat. */
    synapsys::ui::ChosenEdge chosenEdge() const override { return synapsys::ui::ChosenEdge::Right; }

    void paintRow(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    /** @brief Masked avatars, keyed by content hash rather than by username. */
    mutable QHash<QString, QPixmap> avatarCache_;

    /** @brief The circular avatar for one row, decoding it on first use. */
    QPixmap avatarFor(const QModelIndex& index, int diameter,
                      const QPalette& palette) const;
};
