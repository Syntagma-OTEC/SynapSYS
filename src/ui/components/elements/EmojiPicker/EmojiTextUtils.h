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

    /**
     * @brief Lays text out word-wrapped, with its emoji runs enlarged.
     *
     * Afterwards @p layout holds positioned lines and can be painted directly.
     *
     * @param layout Layout to populate; the caller owns it and it must outlive the draw.
     * @param text Text to lay out.
     * @param baseFont Base font for everything that is not an emoji.
     * @param width Wrap width in pixels.
     * @param scale Multiplier applied to the base point size for emoji runs.
     * @param overridePointSize An exact point size for emoji runs, or -1 to use @p scale.
     * @param extraFormats Further styled runs, such as mentions, applied after the emoji ones.
     * @return The bounding size: the width, and the summed line heights.
     */
    QSize layoutText(QTextLayout &layout, const QString &text, const QFont &baseFont,
                      int width, qreal scale = 1.5, qreal overridePointSize = -1.0,
                      const QVector<QTextLayout::FormatRange> &extraFormats = {});

} // namespace EmojiTextUtils