#pragma once

#include <QCache>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QString>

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
    static AvatarCache& instance();

    /**
     * @brief Returns the best pixmap currently available for (key, size).
     *
     * If nothing is cached yet, or the source changed since what's cached,
     * this kicks off an async decode and returns immediately — either the
     * previous (stale) pixmap for this key, if any, or a null QPixmap.
     * Connect to avatarReady() to know when a fresher one has landed.
     */
    QPixmap get(const QString& key, const QString& base64Source, int size);

signals:
    /** @brief Fired on the GUI thread once a decode for `key` finishes. */
    void avatarReady(const QString& key);

private:
    struct Entry {
        QString source;
        QPixmap pixmap;
    };
    AvatarCache();

    /** @brief Queues an off-thread decode for (cacheKey), unless one is already in flight. */
    void requestDecode(const QString& cacheKey, const QString& key,
                        const QString& base64Source, int size);

    /**
     * @brief Off-thread: base64 decode, scale, and bake a circular alpha mask.
     *
     * Only touches local QImage/QPainter state — QImage (unlike QPixmap) is
     * safe to build off the GUI thread, which is what makes this runnable
     * via QtConcurrent at all.
     */
    static QImage decodeAndMask(const QString& base64Source, int size);

    QCache<QString, Entry> m_cache;
    QSet<QString> m_pending;
};
