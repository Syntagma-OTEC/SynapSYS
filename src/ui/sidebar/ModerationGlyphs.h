/**
 * @file ModerationGlyphs.h
 * @brief The clock of slow mode and time-outs, and the crossed-out pen of a lock, in one colour.
 * @author SashexSRB
 *
 * Two of the app's icons (see Icons.h), and how a channel row places them.
 */
#pragma once

#include "src/ui/base/Icons.h"

#include <QColor>
#include <QPainter>
#include <QPixmap>

namespace synapsys::ui {

    /**
     * @brief The clock of slow mode and time-outs.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio.
     */
    inline QPixmap clockGlyph(int size, const QColor& colour, qreal ratio) {
        return iconPixmap(u"timeout", size, colour, ratio);
    }

    /**
     * @brief A pen with a stroke through it: no writing here.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio.
     */
    inline QPixmap writeOffGlyph(int size, const QColor& colour, qreal ratio) {
        return iconPixmap(u"write-off", size, colour, ratio);
    }

    /**
     * @brief Draws a channel row's slow-mode clock and lock pen, right to left, ending at @p right.
     * @return The width they took, gap included; 0 when the row has neither.
     */
    inline int paintModerationMarks(QPainter* painter, int right, int centreY, bool slow, bool locked,
                                    const QColor& muted, const QColor& warning, qreal ratio) {
        constexpr int kSize = 12;
        int x = right;
        if (locked) {
            x -= kSize;
            painter->drawPixmap(x, centreY - kSize / 2, writeOffGlyph(kSize, warning, ratio));
            x -= 6;
        }
        if (slow) {
            x -= kSize;
            painter->drawPixmap(x, centreY - kSize / 2, clockGlyph(kSize, muted, ratio));
            x -= 6;
        }
        return right - x;
    }
}
