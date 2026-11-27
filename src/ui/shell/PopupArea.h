/**
 * @file PopupArea.h
 * @brief Where a popup may open: over the window it belongs to, on the screen.
 * @author SashexSRB
 */

#pragma once

#include <QPoint>
#include <QRect>

#include <optional>

class QWidget;

namespace synapsys::ui {

    /** @brief The area a popup may take. @return That window's area inside the screen's free area, a little in from the window's edges. */
    QRect popupArea(const QWidget* popup, const QPoint& near);

    /** @brief Shows @p popup at @p at by @p anchor, fitted into its window and kept inside; at y @p flipTo when it does not fit. */
    void openPopup(QWidget* popup, QPoint at, const QRect& anchor, std::optional<int> flipTo = std::nullopt);

}
