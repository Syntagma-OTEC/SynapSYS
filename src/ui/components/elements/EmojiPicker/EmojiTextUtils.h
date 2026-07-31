/**
* @file EmojiTextUtils.h
 * @brief Emoji-aware text layout for delegates that paint with raw QPainter::drawText.
 * @author SashexSRB
 *
 * Builds a QTextLayout where emoji runs are rendered in the system emoji font
 * at an enlarged size, while surrounding text keeps the base font. Word wrap
 * and line height are computed by QTextLayout itself, so mixed-size runs on
 * the same line are measured correctly.
 */

#pragma once

#include <QTextLayout>

namespace EmojiTextUtils {

    /**
     * @brief Builds format ranges that enlarge and re-font emoji runs within text.
     * @param text Source text, may contain surrogate-pair codepoints.
     * @param baseFont The font used for non-emoji text.
     * @param scale Multiplier applied to baseFont's point size for emoji runs.
     */
    QVector<QTextLayout::FormatRange> emojiFormatRanges(const QString &text,
                                                         const QFont &baseFont,
                                                         qreal scale, qreal overridePointSize = -1.0);

    /**
     * @brief Lays out text into `layout`, word-wrapped to `width`, with emoji runs enlarged.
     *
     * After calling this, `layout` has valid positioned lines and can be painted
     * directly via layout.draw(painter, topLeft).
     *
     * @param layout Layout object to populate (caller owns it, must outlive the draw call).
     * @param text Text to lay out.
     * @param baseFont Base font for non-emoji runs.
     * @param width Wrap width in pixels.
     * @param scale Multiplier applied to baseFont's point size for emoji runs.
     * @return The total bounding size (width, summed line heights).
     */
    QSize layoutText(QTextLayout &layout, const QString &text, const QFont &baseFont,
                      int width, qreal scale = 1.5, qreal overridePointSize = -1.0);

} // namespace EmojiTextUtils