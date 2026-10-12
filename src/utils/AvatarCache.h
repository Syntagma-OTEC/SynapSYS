/**
 * @file AvatarCache.h
 * @brief In-memory cache of decoded, circle-masked avatar pixmaps.
 * @author SashexSRB
 *
 * Sits between AvatarStore, which holds the base64 images, and the delegates
 * that paint them. Everything expensive happens once per (key, size) pair and
 * off the GUI thread, so paint() never decodes and never blocks.
 *
 * An animated avatar plays while it is drawn, and only then: get() hands out
 * its current frame, a few are played at once at most, and one nobody has
 * asked for in a moment is let go. framesAdvanced() says when to draw again.
 */

#pragma once

#include <QCache>
#include <QElapsedTimer>
#include <QHash>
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
class PictureMovie;
class QTimer;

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
     * @param still The first frame of an animated avatar, which then never plays.
     * @return The cached pixmap, which may be stale or null.
     */
    QPixmap get(const QString& key, const QString& base64Source, int size, bool still = false);

    /** @brief Most animated avatars played at once; past it, the one drawn longest ago stops. */
    static constexpr int kMaxAnimations = 16;

signals:
    /**
     * @brief Fired on the GUI thread once a decode finishes.
     * @param key The avatar that is now current in the cache.
     */
    void avatarReady(const QString& key);

    /**
     * @brief Animated avatars have moved on a frame.
     *
     * At most every few dozen milliseconds, whatever they play at: whatever
     * draws avatars and should show them moving redraws on it.
     */
    void framesAdvanced();

    /**
     * @brief The same moment as framesAdvanced(), naming the avatars that moved.
     *
     * For a list, which draws again only the rows showing one of them
     * rather than all of it.
     *
     * @param keys The keys whose frame changed.
     */
    void framesAdvancedFor(const QSet<QString>& keys);

private:
    /**
     * @struct Entry
     * @brief One cached pixmap and the source it was decoded from.
     */
    struct Entry {
        QString source;           ///< The base64 this pixmap came from, to detect changes.
        QPixmap pixmap;           ///< The decoded, scaled, masked image; the first frame of an animation.
        bool    animated = false; ///< A GIF that passed PictureMovie::playable(), off the GUI thread.
    };

    /** @brief What the worker hands back. */
    struct Decoded {
        QImage masked;
        bool   animated = false;
    };

    /** @brief One avatar playing, and its current frame at each size it is drawn at. */
    struct Animation {
        QString       source;
        PictureMovie* movie = nullptr;
        qint64        lastShownMs = 0;
        QHash<int, QPair<int, QPixmap>> frames; ///< size -> (frame number, masked pixmap)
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
    static Decoded decodeAndMask(const QString& base64Source, int size);

    /** @brief Scales an image to fill a square and bakes in the circular mask. */
    static QImage maskToCircle(const QImage& image, int size);

    /**
     * @brief The current frame of an animated avatar, starting it if it is not playing.
     * @return Null if it cannot be played.
     */
    QPixmap animatedFrame(const QString& key, const QString& base64Source, int size);

    /** @brief Lets go of animations nobody has drawn in a moment. */
    void sweepAnimations();

public:
    /**
     * @brief Decodes image bytes that came from the network, and nothing else.
     *
     * PNG, format sniffing off and a size ceiling; or a GIF, whose first frame
     * comes from ImagePrep::decode() under the animation limits, on a canvas
     * no larger than PictureMovie::kMaxCanvas. Avatars and server icons are
     * bytes another party chose, and this is the one place they meet a codec.
     *
     * @param bytes The image data.
     * @return The image, null if it is neither within limits.
     */
    static QImage decodeUntrusted(const QByteArray& bytes);

private:

    /** @brief Decoded pixmaps, keyed by avatar key and size. */
    QCache<QString, Entry> m_cache;

    /** @brief Cache keys with a decode already in flight. */
    QSet<QString> m_pending;

    /** @brief Animated avatars playing, by key. */
    QHash<QString, Animation*> m_animations;

    /** @brief Coalesces frame changes into framesAdvanced(). */
    QTimer* m_frameTimer = nullptr;

    /** @brief The keys whose frame changed since the last framesAdvanced(). */
    QSet<QString> m_advanced;

    /** @brief Calls sweepAnimations(). */
    QTimer* m_sweepTimer = nullptr;

    /** @brief When each animation was last drawn is measured on this. */
    QElapsedTimer m_clock;
};
