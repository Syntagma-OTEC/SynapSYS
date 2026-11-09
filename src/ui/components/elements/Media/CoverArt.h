/**
 * @file CoverArt.h
 * @brief The cover of a sound or an album that has no picture: a gradient of its own.
 * @author SashexSRB
 *
 * Two hues picked from what it is (a sound's file, an album's id), so the
 * same one looks the same wherever it shows and two side by side differ;
 * dark enough for white words and marks over it in either theme.
 */

#pragma once

#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QPixmap>
#include <QRadialGradient>
#include <QRectF>
#include <QString>

#include <algorithm>
#include <cstdint>

namespace synapsys::ui::cover {

    /**
     * @return The same number for the same @p seed on every device and every run: FNV-1a over its UTF-16,
     *         mixed again, so seeds a character apart (an album's "1" and "2") land far apart.
     */
    inline uint32_t seedHash(const QString& seed) {
        uint32_t h = 2166136261u;
        for (const QChar c : seed) {
            h ^= c.unicode();
            h *= 16777619u;
        }
        h ^= h >> 16;
        h *= 0x85ebca6bu;
        h ^= h >> 13;
        h *= 0xc2b2ae35u;
        h ^= h >> 16;
        return h;
    }

    /** @return The gradient's two colors for @p seed: a hue and a neighbor of it. */
    inline std::pair<QColor, QColor> colors(const QString& seed) {
        const uint32_t h = seedHash(seed);
        const int first = static_cast<int>(h % 360);
        const int second = (first + 40 + static_cast<int>((h >> 12) % 60)) % 360;
        return { QColor::fromHsl(first, 165, 108), QColor::fromHsl(second, 175, 60) };
    }

    /** @brief Fills @p box with @p seed's gradient: corner to corner, lit a little at the top, darker at the foot. */
    inline void paint(QPainter& p, const QRectF& box, const QString& seed) {
        const auto [from, to] = colors(seed);
        QLinearGradient across(box.topLeft(), box.bottomRight());
        across.setColorAt(0.0, from);
        across.setColorAt(1.0, to);
        p.fillRect(box, across);

        QRadialGradient light(box.left() + box.width() * 0.25, box.top() + box.height() * 0.2, std::max(box.width(), box.height()) * 0.9);
        light.setColorAt(0.0, QColor(255, 255, 255, 46));
        light.setColorAt(1.0, QColor(255, 255, 255, 0));
        p.fillRect(box, light);

        QLinearGradient foot(box.topLeft(), box.bottomLeft());
        foot.setColorAt(0.5, QColor(0, 0, 0, 0));
        foot.setColorAt(1.0, QColor(0, 0, 0, 70));
        p.fillRect(box, foot);
    }

    /** @return @p seed's gradient as a picture @p size big, at @p ratio device pixels each. */
    inline QPixmap pixmap(const QString& seed, const QSize& size, qreal ratio = 1.0) {
        QPixmap pm((QSizeF(size) * ratio).toSize().expandedTo(QSize(1, 1)));
        pm.setDevicePixelRatio(ratio);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        paint(p, QRectF(QPointF(0, 0), QSizeF(size)), seed);
        return pm;
    }
}
