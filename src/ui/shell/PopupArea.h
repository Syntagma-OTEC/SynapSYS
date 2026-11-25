/**
 * @file PopupArea.h
 * @brief Where a popup may open: over the window it belongs to, on the screen.
 * @author SashexSRB
 *
 * A popup is a window of its own, and was only ever kept on the screen. In a
 * window snapped to a corner that let it hang off the window's side, over
 * whatever is beside it. These keep it inside the window, a little in from
 * its edges, and make one wider or taller than that window small enough.
 */

#pragma once

#include <QPoint>
#include <QRect>

#include <optional>

class QWidget;

namespace synapsys::ui {

    /**
     * @brief The area a popup may take.
     * @param popup The popup; the window it belongs to is its parent's, or the active one.
     * @param near A point on the screen it opens on, as the middle of what it was opened from.
     * @return That window's area inside the screen's free area, a little in from the window's edges.
     */
    QRect popupArea(const QWidget* popup, const QPoint& near);

    /** @brief Shows @p popup at @p at by @p anchor, fitted into its window and kept inside; at y @p flipTo when it does not fit. */
    void openPopup(QWidget* popup, QPoint at, const QRect& anchor, std::optional<int> flipTo = std::nullopt);

}
