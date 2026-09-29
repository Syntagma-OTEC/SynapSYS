#include "AvatarCache.h"

#include <QBuffer>
#include <QImageReader>

#include <QByteArray>
#include <QFutureWatcher>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

AvatarCache& AvatarCache::instance() {
    static AvatarCache cache;
    return cache;
}

QPixmap AvatarCache::get(const QString& key, const QString& base64Source, int size) {
    const QString cacheKey = key + QLatin1Char('|') + QString::number(size);

    if (Entry* cached = m_cache.object(cacheKey)) {
        if (cached->source == base64Source)
            return cached->pixmap; // already up to date
        requestDecode(cacheKey, key, base64Source, size);
        return cached->pixmap; // stale, but better than flashing blank while the new one decodes
    }

    requestDecode(cacheKey, key, base64Source, size);
    return QPixmap();
}

AvatarCache::AvatarCache() { m_cache.setMaxCost(16 * 1024 * 1024); }

void AvatarCache::requestDecode(const QString& cacheKey, const QString& key,
                    const QString& base64Source, int size) {
    if (base64Source.isEmpty()) {
        m_cache.insert(cacheKey, new Entry{base64Source, QPixmap()}, 1);
        return;
    }
    if (m_pending.contains(cacheKey)) return; // already decoding this exact key+source+size
    m_pending.insert(cacheKey);

    auto* watcher = new QFutureWatcher<QImage>(this);
    connect(watcher, &QFutureWatcher<QImage>::finished, this,
            [this, watcher, cacheKey, key, base64Source]() {
        QImage img = watcher->result();
        watcher->deleteLater();
        m_pending.remove(cacheKey);

        QPixmap pixmap = QPixmap::fromImage(img);
        const int cost = qMax(pixmap.width() * pixmap.height() * 4, 1);
        m_cache.insert(cacheKey, new Entry{base64Source, pixmap}, cost);
        emit avatarReady(key);
    });

    watcher->setFuture(QtConcurrent::run([base64Source, size]() {
        return decodeAndMask(base64Source, size);
    }));
}

QImage AvatarCache::decodeUntrusted(const QByteArray& bytes) {
    if (bytes.isEmpty()) return QImage();

    // No allocation limit set here: it is process-wide, and lowering it for
    // avatars made message images fail to decode whenever one was being read
    // at the same time. The edge check below bounds what an avatar can cost.

    QByteArray copy = bytes;
    QBuffer buffer(&copy);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoDetectImageFormat(false);
    reader.setFormat("png");
    reader.setAutoTransform(false);

    constexpr int kMaxEdge = 2048;
    const QSize size = reader.size();
    if (!size.isValid() || size.width() <= 0 || size.height() <= 0) return QImage();
    if (size.width() > kMaxEdge || size.height() > kMaxEdge) return QImage();

    return reader.read();
}

QImage AvatarCache::decodeAndMask(const QString& base64Source, int size) {
    QImage img = decodeUntrusted(QByteArray::fromBase64(base64Source.toUtf8()));
    if (img.isNull()) return QImage();

    // KeepAspectRatioByExpanding then stretched to exactly size x size, matching
    // what drawPixmap(rect, pixmap) did implicitly for non-square avatars.
    QImage scaled = img.scaled(size, size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);

    QImage masked(size, size, QImage::Format_ARGB32_Premultiplied);
    masked.fill(Qt::transparent);
    QPainter p(&masked);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.addEllipse(0, 0, size, size);
    p.setClipPath(path);
    p.drawImage(QRect(0, 0, size, size), scaled);
    p.end();

    return masked;
}
