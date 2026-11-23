/**
 * @file FileGlyph.h
 * @brief How a file that is not a picture is drawn: a page with its extension on it.
 * @author SashexSRB
 *
 * Nothing about the file is read to draw it, only its name, so the same
 * glyph serves the composer's tray and a message's file card, and says
 * nothing a name would not.
 */

#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>

class QPainter;
class QRectF;

namespace FileGlyph {

    /**
     * @brief Paints the glyph for a file.
     * @param painter Where.
     * @param box The box it fills, taller than wide works best.
     * @param fileName The file's name, whose extension goes on it.
     * @param paper The page's colour.
     * @param ink Its outline and the extension's colour.
     */
    void paint(QPainter* painter, const QRectF& box, const QString& fileName, const QColor& paper, const QColor& ink);

    /**
     * @brief The glyph as a picture.
     * @param fileName The file's name.
     * @param size Its size in logical pixels.
     * @param dpr The device pixel ratio.
     * @param paper The page's colour.
     * @param ink Its outline and the extension's colour.
     * @return The picture.
     */
    QPixmap pixmap(const QString& fileName, const QSize& size, qreal dpr, const QColor& paper, const QColor& ink);

    /**
     * @brief The colour a kind of file is marked with: archives, documents, media, code, anything else.
     * @param fileName The file's name.
     * @return The colour of the band along the page's foot.
     */
    QColor accentFor(const QString& fileName);

    /**
     * @brief A size as people read it: "824 KB", "24.1 MB".
     * @param bytes The size.
     * @return The text, in the current locale.
     */
    QString sizeText(qint64 bytes);

    /**
     * @brief A length as a player shows it: "0:42", "12:05", "1:02:33".
     * @param ms The length.
     * @return The text.
     */
    QString durationText(qint64 ms);
}
