#pragma once

#include <QRect>
#include <QSize>

#include <cmath>

namespace synapsys::voice {

    /**
     * @brief The part of a captured frame that is the chosen screen.
     *
     * On X11, Qt's screen capture grabs the whole desktop, every monitor side by
     * side, whichever screen it was given (and fails for any but the first).
     * The frame is then cut to the chosen screen's rectangle on the desktop.
     *
     * @param frame The captured frame's size, in device pixels.
     * @param screen The chosen screen's geometry, in logical pixels.
     * @param desktop Every screen's geometry together (QScreen::virtualGeometry()).
     * @param ratio The screens' device pixel ratio.
     * @return The rectangle to keep, even-sized; an empty one when the frame is already that screen alone.
     */
    inline QRect screenCrop(const QSize& frame, const QRect& screen, const QRect& desktop, double ratio) {
        const auto px = [ratio](int v) { return int(std::lround(v * ratio)); };
        const QSize desktopPx(px(desktop.width()), px(desktop.height()));
        if (desktop == screen || frame != desktopPx) return {};

        QRect keep(px(screen.x() - desktop.x()), px(screen.y() - desktop.y()), px(screen.width()), px(screen.height()));
        keep &= QRect(QPoint(0, 0), frame);
        keep.setWidth(keep.width() & ~1);
        keep.setHeight(keep.height() & ~1);
        return keep;
    }

}
