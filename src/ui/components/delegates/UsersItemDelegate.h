/**
 * @file UsersItemDelegate.h
 * @brief Paints one roster row the way Discord lists members.
 * @author SashexSRB
 *
 * A round avatar with the presence dot set into its corner, the name in the
 * colour of the highest coloured role, and the member's custom status on a
 * line of its own beneath it. Members who are not connected fade back until
 * pointed at.
 */

#pragma once

#include <QStyledItemDelegate>
#include <QHash>
#include <QPixmap>
#include "src/ui/components/models/UsersTreeModel.h"

/**
 * @class UsersItemDelegate
 * @brief Draws users in the roster tree with masked avatars, presence and status.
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
     * @param palette The palette the placeholder takes its colour from.
     * @return The masked pixmap; their initial if they have no avatar, a faint placeholder until it arrives.
     */
    QPixmap avatarFor(const QModelIndex& index, int diameter,
                      const QPalette& palette) const;

    /**
     * @brief The colour of one row's presence dot.
     * @param index The row to look at.
     * @return Green when connected, red when banned; invalid, for no dot, when offline.
     */
    QColor statusColor(const QModelIndex& index) const;
};
