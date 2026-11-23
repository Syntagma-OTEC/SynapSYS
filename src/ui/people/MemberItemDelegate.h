/**
 * @file MemberItemDelegate.h
 * @brief Paints one member of the manage-users list as a card.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QPalette>
#include <QPixmap>
#include <QStyledItemDelegate>

#include "src/model/Role.h"

/**
 * @class MemberItemDelegate
 * @brief Avatar with a presence dot, name, status, and a role pill.
 */
class MemberItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    /**
     * @brief Builds the delegate.
     * @param currentUserId The acting account, marked "(you)".
     * @param parent Qt parent object.
     */
    MemberItemDelegate(qint64 currentUserId, QObject* parent = nullptr);

    /**
     * @brief Paints one member.
     * @param painter The painter.
     * @param option Style options for the row.
     * @param index The member.
     */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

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

    /**
     * @brief A member's avatar, or their initial on a colour of their own if they have none.
     * @param username The member.
     * @param avatarBase64 Their avatar, or empty.
     * @param size Edge length in logical pixels.
     * @param presence The dot's colour; invalid for none.
     * @param ringColour What the dot is ringed with, the background behind it.
     * @param key What the decoded picture is cached under; empty for the name (a server's: serverKey()).
     * @return The picture, circular.
     */
    static QPixmap avatarFor(const QString& username, const QString& avatarBase64, int size,
                             const QColor& presence, const QColor& ringColour, const QString& key = QString());

    /**
     * @return What a server's picture is cached under: its own content. A server's name is its own choice and
     *         not unique; cached under it, two servers of one name would show each other's picture.
     */
    static QString serverKey(const QString& iconBase64);

private:
    /** @brief The acting account. */
    qint64 currentUserId_;
};
