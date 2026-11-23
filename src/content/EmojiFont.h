/**
 * @file EmojiFont.h
 * @brief Platform-specific system emoji font resolution.
 * @author SashexSRB
 */

#pragma once

#include <QFont>
#include <QString>

/**
 * @namespace EmojiFont
 * @brief Names the system emoji font and sizes glyphs against body text.
 */
namespace EmojiFont {

    /**
     * @brief The system emoji font for the platform this was built for.
     * @return The family name.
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
     * @brief A font set to the system emoji family.
     * @param pointSize Desired point size.
     * @return The configured font.
     */
    inline QFont font(int pointSize = 18) {
        QFont f(familyName());
        f.setPointSize(pointSize);
        return f;
    }

    /**
     * @brief How much larger emoji are drawn than the text around them.
     * @return The multiplier.
     */
    inline constexpr qreal defaultScale() { return 1.35; }

    /**
     * @brief A font's point size, scaled.
     *
     * Handles fonts configured in pixels, where QFont::pointSizeF() is -1.
     *
     * @param baseFont The font to measure.
     * @param scale The multiplier to apply.
     * @return The scaled point size.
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