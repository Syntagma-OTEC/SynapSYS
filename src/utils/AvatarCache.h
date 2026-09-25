/**
 * @file AvatarCache.h
 * @brief In-memory cache of decoded, circle-masked avatar pixmaps.
 * @author SashexSRB
 *
 * Sits between AvatarStore, which holds the base64 images, and the delegates
 * that paint them. Everything expensive happens once per (key, size) pair and
 * off the GUI thread, so paint() never decodes and never blocks.
 */

#pragma once

#include <QCache>
#include <QImage>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QString>

/**
 * @class AvatarCache
 * @brief Decodes, scales, and circle-masks avatar images, cached by key and size.
 *
 * The circular mask is baked into the cached pixmap at decode time rather than
 * re-clipped on every repaint of every visible row, and decoding runs on a
 * worker thread so the first use of an avatar does not stall painting.
 */
class AvatarCache : public QObject {
    Q_OBJECT

public:
    /**
     * @brief The process-wide cache.
     * @return The single instance.
     */
    static AvatarCache& instance();

    /**
     * @brief The best pixmap currently available for a key and size.
     *
     * Never blocks: on a miss it starts an async decode and returns the stale
     * pixmap for this key, or a null one. avatarReady() fires when the real
     * one has landed.
     *
     * @param key Identifies the avatar, normally its content hash.
     * @param base64Source The image to decode if nothing suitable is cached.
     * @param size Edge length in pixels of the pixmap wanted.
     * @return The cached pixmap, which may be stale or null.
     */
    QPixmap get(const QString& key, const QString& base64Source, int size);

signals:
    /**
     * @brief Fired on the GUI thread once a decode finishes.
     * @param key The avatar that is now current in the cache.
     */
    void avatarReady(const QString& key);

private:
    /**
     * @struct Entry
     * @brief One cached pixmap and the source it was decoded from.
     */
    struct Entry {
        QString source; ///< The base64 this pixmap came from, to detect changes.
        QPixmap pixmap; ///< The decoded, scaled, masked image.
    };

    /** @brief Private: the cache is reached through instance(). */
    AvatarCache();

    /**
     * @brief Queues an off-thread decode unless one is already in flight.
     * @param cacheKey The key and size combined, as stored in @ref m_cache.
     * @param key Identifies the avatar, normally its content hash.
     * @param base64Source The image to decode.
     * @param size Edge length in pixels.
     */
    void requestDecode(const QString& cacheKey, const QString& key,
                        const QString& base64Source, int size);

    /**
     * @brief Off-thread: base64 decode, scale, and bake a circular alpha mask.
     *
     * Returns a QImage rather than a QPixmap because only QImage is safe to
     * build off the GUI thread, which is what makes this runnable at all.
     *
     * @param base64Source The image to decode.
     * @param size Edge length in pixels.
     * @return The masked image, null if the source did not decode.
     */
    static QImage decodeAndMask(const QString& base64Source, int size);

public:
    /**
     * @brief Decodes image bytes that came from the network, and nothing else.
     *
     * PNG only, format sniffing off, an allocation ceiling and a size ceiling.
     * Avatars and server icons are bytes another party chose, and this is the
     * one place they meet a codec.
     *
     * @param bytes The image data.
     * @return The image, null if it is not a PNG within limits.
     */
    static QImage decodeUntrusted(const QByteArray& bytes);

private:

    /** @brief Decoded pixmaps, keyed by avatar key and size. */
    QCache<QString, Entry> m_cache;

    /** @brief Cache keys with a decode already in flight. */
    QSet<QString> m_pending;
};
