/**
* @file EmojiFont.h
 * @brief Platform-specific system emoji font resolution.
 * @author SashexSRB
 */

#pragma once

#include <QFont>
#include <QString>

namespace EmojiFont {

    /**
     * @brief Returns the system emoji font family name for the current platform.
     */
    inline QString familyName() {
#if defined(Q_OS_WIN)
        return QStringLiteral("Segoe UI Emoji");
#elif defined(Q_OS_MACOS)
        return QStringLiteral("Apple Color Emoji");
#else
        return QStringLiteral("Noto Color Emoji");
#endif
    }

    /**
     * @brief Convenience constructor for a QFont set to the system emoji family.
     * @param pointSize Desired point size.
     */
    inline QFont font(int pointSize = 18) {
        QFont f(familyName());
        f.setPointSize(pointSize);
        return f;
    }

    /**
     * @brief Ratio by which emoji glyphs should be scaled relative to surrounding body text.
     */
    inline constexpr qreal defaultScale() { return 1.35; }

    /**
     * @brief Returns baseFont's point size scaled by `scale`, safely handling
     * fonts configured with pixel size instead of point size (where
     * QFont::pointSizeF() returns -1).
     */
    inline qreal scaledPointSize(const QFont &baseFont, qreal scale) {
        qreal basePt = baseFont.pointSizeF();
        if (basePt <= 0) {
            const int px = baseFont.pixelSize();
            if (px > 0) {
                // Standard 96 DPI px->pt conversion, consistent with Qt's own internal conversion.
                basePt = px * 72.0 / 96.0;
            } else {
                basePt = 12.0; // sane fallback if neither is set
            }
        }
        return basePt * scale;
    }

} // namespace EmojiFont