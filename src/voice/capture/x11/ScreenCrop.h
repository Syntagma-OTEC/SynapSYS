#pragma once

#include <QRect>
#include <QSize>

#include <cmath>

namespace synapsys::voice {

    /** @brief The part of a captured frame that is the chosen screen. */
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
