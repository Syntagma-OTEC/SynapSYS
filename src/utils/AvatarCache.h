#pragma once

#include <QCache>
#include <QSet>
#include <QPixmap>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QByteArray>
#include <QString>
#include <QObject>
#include <QFutureWatcher>
#include <QtConcurrent>

/**
 * @class AvatarCache
 * @brief Decodes, scales, and circle-masks avatar images, cached by key+size.
 *
 * Two things make this safe to call from paint():
 *  - The circular mask is baked into the cached pixmap once, at decode time,
 *    instead of every delegate re-clipping a fresh QPainterPath on every
 *    single repaint of every visible row.
 *  - Decoding (base64 -> QImage -> scale -> mask) happens on a worker thread
 *    via QtConcurrent, so the *first* time a given avatar is needed, paint()
 *    is never blocked waiting for it. get() returns whatever's already
 *    cached (possibly empty, or a stale-but-still-valid previous pixmap)
 *    immediately, and avatarReady() fires once the real one is available so
 *    the caller can repaint just that row.
 */
class AvatarCache : public QObject {
    Q_OBJECT

public:
    static AvatarCache& instance() {
        static AvatarCache cache;
        return cache;
    }

    /**
     * @brief Returns the best pixmap currently available for (key, size).
     *
     * If nothing is cached yet, or the source changed since what's cached,
     * this kicks off an async decode and returns immediately — either the
     * previous (stale) pixmap for this key, if any, or a null QPixmap.
     * Connect to avatarReady() to know when a fresher one has landed.
     */
    QPixmap get(const QString& key, const QString& base64Source, int size) {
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

signals:
    /** @brief Fired on the GUI thread once a decode for `key` finishes. */
    void avatarReady(const QString& key);

private:
    struct Entry {
        QString source;
        QPixmap pixmap;
    };

    AvatarCache() { m_cache.setMaxCost(16 * 1024 * 1024); }

    void requestDecode(const QString& cacheKey, const QString& key,
                        const QString& base64Source, int size)
    {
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

    /**
     * @brief Off-thread: base64 decode, scale, and bake a circular alpha mask.
     *
     * Only touches local QImage/QPainter state — QImage (unlike QPixmap) is
     * safe to build off the GUI thread, which is what makes this runnable
     * via QtConcurrent at all.
     */
    static QImage decodeAndMask(const QString& base64Source, int size) {
        QImage img;
        img.loadFromData(QByteArray::fromBase64(base64Source.toUtf8()));
        if (img.isNull()) return QImage();

        // Same scaling behavior as before: KeepAspectRatioByExpanding, then
        // stretched to exactly size x size — matches what drawPixmap(rect, pixmap)
        // used to do implicitly, so non-square source avatars still render
        // identically to before this change.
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

    QCache<QString, Entry> m_cache;
    QSet<QString> m_pending;
};