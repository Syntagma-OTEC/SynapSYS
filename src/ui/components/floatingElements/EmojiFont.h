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

} // namespace EmojiFont