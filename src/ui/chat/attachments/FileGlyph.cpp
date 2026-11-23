#include "FileGlyph.h"

#include <QFileInfo>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QSet>

namespace FileGlyph {

namespace {
    QString extensionOf(const QString& fileName) {
        return QFileInfo(fileName).suffix().toUpper().left(4);
    }
}

QColor accentFor(const QString& fileName) {
    static const QSet<QString> archives = { "ZIP", "7Z", "RAR", "TAR", "GZ", "XZ", "BZ2", "ZST", "TGZ" };
    static const QSet<QString> documents = { "PDF", "DOC", "DOCX", "ODT", "RTF", "TXT", "MD", "XLS", "XLSX", "ODS",
                                             "CSV", "PPT", "PPTX", "ODP", "EPUB" };
    static const QSet<QString> media = { "MP4", "MKV", "WEBM", "MOV", "M4V", "AVI", "MP3", "FLAC", "OGG", "OPUS",
                                         "WAV", "M4A", "AAC" };
    static const QSet<QString> code = { "C", "H", "CPP", "HPP", "PY", "JS", "TS", "JSON", "XML", "HTML", "CSS",
                                        "SH", "RS", "GO", "JAVA", "KT", "LUA", "SQL", "YML", "YAML", "TOML", "INI" };

    const QString ext = QFileInfo(fileName).suffix().toUpper();

    if (archives.contains(ext))  return QColor(0xba, 0x75, 0x17);
    if (documents.contains(ext)) return QColor(0x37, 0x8a, 0xdd);
    if (media.contains(ext))     return QColor(0xd4, 0x53, 0x7e);
    if (code.contains(ext))      return QColor(0x1d, 0x9e, 0x75);
    return QColor(0x80, 0x84, 0x8e);
}

void paint(QPainter* painter, const QRectF& box, const QString& fileName, const QColor& paper, const QColor& ink) {
    // A page as tall as the box and three quarters as wide, its corner folded.
    const qreal h = box.height();
    const qreal w = std::min(box.width(), h * 0.78);
    const QRectF page(box.center().x() - w / 2, box.top(), w, h);
    const qreal fold = w * 0.3;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    QPainterPath outline;
    outline.moveTo(page.topLeft());
    outline.lineTo(page.right() - fold, page.top());
    outline.lineTo(page.right(), page.top() + fold);
    outline.lineTo(page.bottomRight());
    outline.lineTo(page.bottomLeft());
    outline.closeSubpath();

    QColor edge = ink;
    edge.setAlphaF(0.45);
    painter->setPen(QPen(edge, std::max(1.0, w / 24)));
    painter->setBrush(paper);
    painter->drawPath(outline);

    QPainterPath corner;
    corner.moveTo(page.right() - fold, page.top());
    corner.lineTo(page.right() - fold, page.top() + fold);
    corner.lineTo(page.right(), page.top() + fold);
    painter->setBrush(edge);
    painter->drawPath(corner);

    // The extension on a band of the kind's colour along the foot.
    const QString ext = extensionOf(fileName);
    const QRectF band(page.left(), page.bottom() - h * 0.36, page.width(), h * 0.24);
    painter->setPen(Qt::NoPen);
    painter->setBrush(accentFor(fileName));
    painter->drawRect(band.adjusted(w * 0.08, 0, -w * 0.08, 0));

    if (!ext.isEmpty()) {
        QFont f = QGuiApplication::font();
        f.setBold(true);
        f.setPixelSize(std::max(6, int(band.height() * 0.72)));

        // Shrunk until it fits: a four letter extension on a small page.
        while (f.pixelSize() > 6 && QFontMetricsF(f).horizontalAdvance(ext) > band.width() * 0.8)
            f.setPixelSize(f.pixelSize() - 1);

        painter->setFont(f);
        painter->setPen(Qt::white);
        painter->drawText(band, Qt::AlignCenter, ext);
    }

    painter->restore();
}

QPixmap pixmap(const QString& fileName, const QSize& size, qreal dpr, const QColor& paper, const QColor& ink) {
    QPixmap pm(size * dpr);
    pm.setDevicePixelRatio(dpr);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    paint(&p, QRectF(QPointF(0, 0), QSizeF(size)).adjusted(1, 1, -1, -1), fileName, paper, ink);
    return pm;
}

QString sizeText(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

QString durationText(qint64 ms) {
    const qint64 total = std::max<qint64>(0, ms / 1000);
    const qint64 h = total / 3600, m = (total / 60) % 60, s = total % 60;

    if (h > 0) return QStringLiteral("%1:%2:%3").arg(h).arg(m, 2, 10, QLatin1Char('0')).arg(s, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QLatin1Char('0'));
}

}
