/**
* @file EmojiTextUtils.h
 * @brief Finds the emoji runs in text, so they can be drawn in the emoji font.
 * @author SashexSRB
 *
 * Emoji runs are rendered in the system emoji font at an enlarged size,
 * while surrounding text keeps the base font. MessageDocument applies these
 * ranges to every message it lays out.
 */

#pragma once

#include <QTextLayout>

/**
 * @namespace EmojiTextUtils
 * @brief Lays out mixed emoji and text for delegates that paint by hand.
 */
namespace EmojiTextUtils {

    /**
     * @brief Builds format ranges that enlarge and re-font the emoji runs in text.
     * @param text Source text, which may contain surrogate pairs.
     * @param baseFont The font used for everything that is not an emoji.
     * @param scale Multiplier applied to the base point size for emoji runs.
     * @param overridePointSize An exact point size for emoji runs, or -1 to use @p scale.
     * @return One range per emoji run.
     */
    QVector<QTextLayout::FormatRange> emojiFormatRanges(const QString &text,
                                                         const QFont &baseFont,
                                                         qreal scale, qreal overridePointSize = -1.0);

} // namespace EmojiTextUtils