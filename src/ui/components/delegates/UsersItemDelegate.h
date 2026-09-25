/**
 * @file UsersItemDelegate.h
 * @brief Paints one roster row: circular avatar, name, and a status dot.
 * @author SashexSRB
 */

#pragma once

#include <QStyledItemDelegate>
#include <QHash>
#include <QPixmap>
#include "src/ui/components/models/UsersTreeModel.h"

/**
 * @class UsersItemDelegate
 * @brief Draws users in the roster tree with masked avatars and status colours.
 */
class UsersItemDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    /**
     * @brief Builds the delegate.
     * @param parent Qt parent object.
     */
    explicit UsersItemDelegate(QObject* parent = nullptr) : QStyledItemDelegate(parent) {}

    /**
     * @brief Paints one roster row.
     * @param painter The painter to draw with.
     * @param option Style options for the row.
     * @param index The row being drawn.
     */
    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    /**
     * @brief The height and width one roster row needs.
     * @param option Style options for the row.
     * @param index The row being measured.
     * @return The suggested size.
     */
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

private:
    /**
     * @brief Masked avatars, keyed by content hash rather than by username.
     *
     * Keying on the hash is what makes a rename free: the picture has not
     * changed, so the cached pixmap is still the right one.
     */
    mutable QHash<QString, QPixmap> avatarCache_;

    /**
     * @brief The circular avatar for one row, decoding it on first use.
     * @param index The row to draw for.
     * @param diameter Edge length in pixels.
     * @return The masked pixmap, null if the row has no avatar yet.
     */
    QPixmap avatarFor(const QModelIndex& index, int diameter,
                      const QPalette& palette) const;

    /**
     * @brief The colour of one row's status dot.
     * @param index The row to look at.
     * @return Green, grey or red, by presence.
     */
    QColor statusColor(const QModelIndex& index) const;
};
