/**
 * @file FileGlyph.h
 * @brief How a file that is not a picture is drawn: a page with its extension on it.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QPixmap>
#include <QString>

class QPainter;
class QRectF;

namespace FileGlyph {

    /** @brief Paints the glyph for a file. */
    void paint(QPainter* painter, const QRectF& box, const QString& fileName, const QColor& paper, const QColor& ink);

    /** @brief The glyph as a picture. @return The picture. */
    QPixmap pixmap(const QString& fileName, const QSize& size, qreal dpr, const QColor& paper, const QColor& ink);

    /** @brief The colour a kind of file is marked with: archives, documents, media, code, anything else. */
    QColor accentFor(const QString& fileName);

    /** @brief A size as people read it: "824 KB", "24.1 MB". @return The text, in the current locale. */
    QString sizeText(qint64 bytes);

    /** @brief A length as a player shows it: "0:42", "12:05", "1:02:33". @return The text. */
    QString durationText(qint64 ms);
}
