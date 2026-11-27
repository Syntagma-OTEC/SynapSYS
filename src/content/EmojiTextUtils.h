/**
 * @file EmojiTextUtils.h
 * @brief Finds the emoji runs in text, so they can be drawn in the emoji font.
 * @author SashexSRB
 */

#pragma once

#include <QTextLayout>

/** @brief Lays out mixed emoji and text for delegates that paint by hand. */
namespace EmojiTextUtils {

    /** @brief Builds format ranges that enlarge and re-font the emoji runs in text. @return One range per emoji run. */
    QVector<QTextLayout::FormatRange> emojiFormatRanges(const QString &text,
                                                         const QFont &baseFont,
                                                         qreal scale, qreal overridePointSize = -1.0);

} // namespace EmojiTextUtils