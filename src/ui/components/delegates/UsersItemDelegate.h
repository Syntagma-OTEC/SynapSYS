/**
 * @file UsersItemDelegate.h
 * @brief Paints one roster row: avatar, name and status.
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
#include "PresenceAvatar.h"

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

    /** @brief A member's row, at 100 % text, and their picture in it. */
    static constexpr int kRowHeight = 44;
    static constexpr int kAvatar = 32;

    /** @brief What one member's row shows (17h-fix: the members list's and a hub's members panel's rows alike). */
    struct MemberLook {
        QPixmap picture;                                         ///< Round, kAvatar px.
        PresenceAvatar::Mark mark = PresenceAvatar::Mark::None;  ///< Set into the picture's corner.
        bool faded = false;                                      ///< Away and not pointed at: stepped back.
        QString name;
        QColor nameColor;
        QString second;                                          ///< The line under the name; empty for none (the name centered).
        bool timedOut = false;                                   ///< An amber clock at the right end.
    };

    /**
     * @brief Draws one member over their row's fill: the picture 10 px in with its mark, the name, the line under it.
     * @param painter The row's painter.
     * @param rect The row.
     * @param look What it shows.
     * @param base The font the name's and the line's are made from.
     * @param palette Where the line's color comes from.
     * @param dpr The device pixel ratio the mark is cut at.
     */
    static void paintMember(QPainter* painter, const QRect& rect, const MemberLook& look, const QFont& base, const QPalette& palette,
                            qreal dpr);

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
};
