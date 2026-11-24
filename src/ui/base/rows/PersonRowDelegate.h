/**
 * @file PersonRowDelegate.h
 * @brief A person's row: their picture 10 px in, their name, and a quieter line under it.
 * @author SashexSRB
 */

#pragma once

#include "RowDelegate.h"

namespace synapsys::ui {

    /** @brief The person row's measures and its two lines; the subclass paints the picture and what is its own. */
    class PersonRowDelegate : public RowDelegate {
    public:
        using RowDelegate::RowDelegate;

        static constexpr int kRowHeight = 44; ///< At 100 % text.
        static constexpr int kPicture = 32;   ///< The round picture's edge.

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;

        /** @return Where the picture goes in @p row. */
        static QRect pictureRect(const QRect& row);

        /** @brief @p name in @p nameColor over @p second in @p secondColor (@p secondWidth wide, -1: as the name), centred; @return their top. */
        static int paintLines(QPainter* p, const QRect& row, int x, int width, const QString& name, const QFont& nameFont,
                              const QColor& nameColor, const QString& second, const QColor& secondColor, int secondWidth = -1);
    };
}
