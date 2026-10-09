/**
 * @file ModerationGlyphs.h
 * @brief The clock of slow mode and time-outs, and the crossed-out pen of a lock, drawn in one colour.
 * @author SashexSRB
 *
 * Painted rather than loaded, so every list, card and tree that shows them
 * needs nothing beyond QPainter. Solid shapes, like the client's other icons.
 */
#pragma once

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace synapsys::ui {

    /**
     * @brief A clock face with its hands.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio to draw at.
     */
    inline QPixmap clockGlyph(int size, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(size, size) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(size / 24.0, size / 24.0);

        QPainterPath face;
        face.setFillRule(Qt::OddEvenFill);
        face.addEllipse(QPointF(12, 12), 9.5, 9.5);
        face.addEllipse(QPointF(12, 12), 7.5, 7.5);
        p.fillPath(face, colour);

        QPainterPath hands;
        hands.moveTo(11, 7);
        hands.lineTo(13, 7);
        hands.lineTo(13, 11.4);
        hands.lineTo(16.1, 13.2);
        hands.lineTo(15.1, 14.9);
        hands.lineTo(11, 12.6);
        hands.closeSubpath();
        p.fillPath(hands, colour);
        return pm;
    }

    /**
     * @brief A pen with a stroke through it: no writing here.
     * @param size Edge in logical pixels.
     * @param colour Its colour.
     * @param ratio Device pixel ratio to draw at.
     */
    inline QPixmap writeOffGlyph(int size, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(size, size) * ratio);
        pm.fill(Qt::transparent);
        pm.setDevicePixelRatio(ratio);

        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.scale(size / 24.0, size / 24.0);

        // The pen's outline, and the stroke cut through it where they cross.
        QPainterPath shape;
        shape.setFillRule(Qt::OddEvenFill);
        shape.moveTo(15, 3.6); shape.lineTo(20.4, 9); shape.lineTo(9.2, 20.2); shape.lineTo(3.8, 20.2); shape.lineTo(3.8, 14.8);
        shape.closeSubpath();
        shape.moveTo(15, 6.4); shape.lineTo(5.8, 15.6); shape.lineTo(5.8, 18.2); shape.lineTo(8.4, 18.2); shape.lineTo(17.6, 9);
        shape.closeSubpath();
        shape.moveTo(3.3, 2.6); shape.lineTo(21.4, 20.7); shape.lineTo(20, 22.1); shape.lineTo(1.9, 4);
        shape.closeSubpath();
        p.fillPath(shape, colour);
        return pm;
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
