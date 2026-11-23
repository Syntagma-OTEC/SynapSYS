/**
 * @file PresenceAvatar.h
 * @brief A round avatar with the presence mark set into its corner.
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

    /** @brief What is set into the corner of a picture. */
    enum class Mark {
        None,          ///< Nothing: not connected, which the row's fade says.
        Online,        ///< A green dot.
        Idle,          ///< An amber crescent.
        DoNotDisturb,  ///< A red dot with a bar across it.
        Invisible,     ///< A grey ring: one's own, chosen to show as not connected.
        Banned         ///< A dark red dot.
    };

    /** @brief The colour of someone connected. */
    inline QColor online() { return QColor(0x3b, 0xa5, 0x5d); }

    /** @brief The colour of someone away. */
    inline QColor idle() { return QColor(0xfa, 0xa6, 0x1a); }

    /** @brief The colour of someone not to be disturbed. */
    inline QColor doNotDisturb() { return QColor(0xf2, 0x3f, 0x43); }

    /** @brief The colour of someone not connected, or not showing it. */
    inline QColor offline() { return QColor(0x80, 0x84, 0x8e); }

    /** @brief The colour of a banned account. */
    inline QColor banned() { return QColor(0xb0, 0x1e, 0x23); }

    /** @return The colour a mark is drawn in; invalid for None. */
    inline QColor colorOf(Mark mark) {
        switch (mark) {
            case Mark::Online:       return online();
            case Mark::Idle:         return idle();
            case Mark::DoNotDisturb: return doNotDisturb();
            case Mark::Invisible:    return offline();
            case Mark::Banned:       return banned();
            case Mark::None:         break;
        }
        return {};
    }

    /**
     * @brief Draws a mark into a square, holes and all.
     *
     * The holes, the crescent's bite, the bar and the ring's middle, are
     * either cut out (@p cut, on a painter whose target can be cleared) or
     * painted in @p hole.
     *
     * @param p Where to draw.
     * @param dot The mark's square.
     * @param mark Which mark.
     * @param cut true to cut the holes out; false to fill them with @p hole.
     * @param hole What the holes are filled with when they are not cut.
     */
    inline void drawMark(QPainter* p, const QRectF& dot, Mark mark, bool cut, const QColor& hole = QColor()) {
        if (mark == Mark::None) return;

        p->save();
        p->setPen(Qt::NoPen);
        p->setBrush(colorOf(mark));
        p->drawEllipse(dot);

        auto punch = [&](const QPainterPath& path) {
            if (cut) {
                p->setCompositionMode(QPainter::CompositionMode_Clear);
                p->setBrush(Qt::black);
            } else {
                p->setBrush(hole);
            }
            p->drawPath(path);
            p->setCompositionMode(QPainter::CompositionMode_SourceOver);
        };

        const qreal d = dot.width();
        QPainterPath path;
        switch (mark) {
            case Mark::Idle:
                // A bite out of the upper left leaves a crescent.
                path.addEllipse(QRectF(dot.left() - d * 0.12, dot.top() - d * 0.12, d * 0.68, d * 0.68));
                punch(path.intersected([&] { QPainterPath c; c.addEllipse(dot); return c; }()));
                break;
            case Mark::DoNotDisturb: {
                const QRectF bar(dot.left() + d * 0.2, dot.center().y() - d * 0.11, d * 0.6, d * 0.22);
                path.addRoundedRect(bar, d * 0.11, d * 0.11);
                punch(path);
                break;
            }
            case Mark::Invisible:
                path.addEllipse(QRectF(dot.center().x() - d * 0.25, dot.center().y() - d * 0.25, d * 0.5, d * 0.5));
                punch(path);
                break;
            default:
                break;
        }

        p->restore();
    }

    /**
     * @brief Draws a picture clipped round, with a mark in its lower right corner.
     *
     * The gap round the mark is cut out of the picture rather than painted in
     * some colour, so whatever is behind, a hover wash included, shows
     * through it.
     *
     * @param painter Where to draw.
     * @param rect The avatar's square.
     * @param picture The picture; drawn clipped to a circle.
     * @param mark What goes in the corner; None for nothing.
     * @param dpr The device pixel ratio to render at.
     */
    inline void paint(QPainter* painter, const QRect& rect, const QPixmap& picture, Mark mark, qreal dpr) {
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

            if (mark != Mark::None) {
                const QRectF dotRect(size - dotSize, size - dotSize, dotSize, dotSize);
                p.setPen(Qt::NoPen);
                p.setCompositionMode(QPainter::CompositionMode_Clear);
                p.setBrush(Qt::black);
                p.drawEllipse(dotRect.adjusted(-gap, -gap, gap, gap));
                p.setCompositionMode(QPainter::CompositionMode_SourceOver);
                drawMark(&p, dotRect, mark, true);
            }
        }

        painter->drawPixmap(rect, face);
    }

}
