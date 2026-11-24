/**
 * @file RowWash.h
 * @brief A list row's ground: lit while pointed at, otherwise a hairline under it.
 * @author SashexSRB
 */

#pragma once

class QPainter;
class QStyleOptionViewItem;

namespace synapsys::ui {

    /** @brief The hover wash over @p option's row, or its hairline @p inset in from either side. */
    void paintRowWash(QPainter* p, const QStyleOptionViewItem& option, int inset);
}
