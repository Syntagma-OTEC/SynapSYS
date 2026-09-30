/**
 * @file PresenceAvatar.h
 * @brief A round avatar with the presence dot set into its corner, as Discord draws it.
 * @author SashexSRB
 *
 * Shared by every list that shows people beside their picture: the members
 * list, the conversation list, and the profile panel under the channels.
 */

#pragma once

#include <QColor>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QRect>

namespace PresenceAvatar {

    /** @brief The colour of someone connected. */
    inline QColor online() { return QColor(0x3b, 0xa5, 0x5d); }

    /** @brief The colour of a banned account. */
    inline QColor banned() { return QColor(0xb0, 0x1e, 0x23); }

    /**
     * @brief Draws a picture clipped round, with a dot in its lower right corner.
     *
     * The gap round the dot is cut out of the picture rather than painted in
     * some colour, so whatever is behind, a hover wash included, shows
     * through it.
     *
     * @param painter Where to draw.
     * @param rect The avatar's square.
     * @param picture The picture; drawn clipped to a circle.
     * @param dot The dot's colour; invalid for no dot.
     * @param dpr The device pixel ratio to render at.
     */
    inline void paint(QPainter* painter, const QRect& rect, const QPixmap& picture, const QColor& dot, qreal dpr) {
        const int size = rect.width();
        const qreal dotSize = std::max(8.0, size * 0.3);
        const qreal gap = std::max(2.0, size * 0.09);

        QPixmap face(QSize(size, size) * dpr);
        face.setDevicePixelRatio(dpr);
        face.fill(Qt::transparent);
        {
            QPainter p(&face);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            QPainterPath clip;
            clip.addEllipse(QRectF(0, 0, size, size));
            p.setClipPath(clip);
            p.drawPixmap(QRect(0, 0, size, size), picture);
            p.setClipping(false);

            if (dot.isValid()) {
                const QRectF dotRect(size - dotSize, size - dotSize, dotSize, dotSize);
                p.setPen(Qt::NoPen);
                p.setCompositionMode(QPainter::CompositionMode_Clear);
                p.setBrush(Qt::black);
                p.drawEllipse(dotRect.adjusted(-gap, -gap, gap, gap));
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);
                p.setBrush(dot);
                p.drawEllipse(dotRect);
            }
        }
        painter->drawPixmap(rect, face);
    }

}
