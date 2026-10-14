#include "AvatarCache.h"
#include "src/theme/DisplayPrefs.h"

#include "ImagePrep.h"
#include "PictureMovie.h"

#include <QBuffer>
#include <QImageReader>
#include <QTimer>

#include <limits>
#include <utility>

#include <QByteArray>
#include <QFutureWatcher>
#include <QPainter>
#include <QPainterPath>
#include <QtConcurrent>

AvatarCache& AvatarCache::instance() {
    static AvatarCache cache;
    return cache;
}

namespace {
    /**
     * @brief Whether @p held is @p source, by its data first: a source is often the very QString it was before.
     *
     * An equal copy, as a reloaded picture cache hands out, is taken on in
     * its place, so the next time is a compare of the data alone rather than
     * of up to a megabyte of base64.
     */
    bool sameSource(QString& held, const QString& source) {
        if (held.constData() == source.constData() && held.size() == source.size()) return true;
        if (held != source) return false;
        held = source;
        return true;
    }

    /** @brief How long an animation is kept after it was last drawn. */
    constexpr qint64 kAnimationIdleMs = 1500;
}

QPixmap AvatarCache::get(const QString& key, const QString& base64Source, int size, bool still) {
    // With reduce motion on, the first frame, unless what draws it is under the pointer.
    still = still || synapsys::theme::DisplayPrefs::frozen();
    const QString cacheKey = key + QLatin1Char('|') + QString::number(size);

    if (Entry* cached = m_cache.object(cacheKey)) {
        if (sameSource(cached->source, base64Source)) {
            if (cached->animated && !still) {
                const QPixmap frame = animatedFrame(key, base64Source, size);
                if (!frame.isNull()) return frame;
            }
            return cached->pixmap; // already up to date
        }
        requestDecode(cacheKey, key, base64Source, size);
        return cached->pixmap; // stale, but better than flashing blank while the new one decodes
    }

    requestDecode(cacheKey, key, base64Source, size);
    return QPixmap();
}

AvatarCache::AvatarCache() {
    m_cache.setMaxCost(16 * 1024 * 1024);
    m_clock.start();

    m_frameTimer = new QTimer(this);
    m_frameTimer->setSingleShot(true);
    m_frameTimer->setInterval(40);
    connect(m_frameTimer, &QTimer::timeout, this, [this] {
        const QSet<QString> advanced = std::exchange(m_advanced, {});
        emit framesAdvanced();
        emit framesAdvancedFor(advanced);
    });

    m_sweepTimer = new QTimer(this);
    m_sweepTimer->setInterval(1000);
    connect(m_sweepTimer, &QTimer::timeout, this, &AvatarCache::sweepAnimations);
}

QPixmap AvatarCache::animatedFrame(const QString& key, const QString& base64Source, int size) {
    Animation*& playing = m_animations[key];
    if (playing && !sameSource(playing->source, base64Source)) {
        delete playing->movie;
        delete playing;
        playing = nullptr;
    }

    if (!playing) {
        // Room for one more, by stopping the one drawn longest ago.
        if (m_animations.size() > kMaxAnimations) {
            QString oldest;
            qint64 oldestMs = std::numeric_limits<qint64>::max();
            for (auto it = m_animations.cbegin(); it != m_animations.cend(); ++it)
                if (it.value() && it.key() != key && it.value()->lastShownMs < oldestMs) {
                    oldest = it.key();
                    oldestMs = it.value()->lastShownMs;
                }

            if (Animation* gone = m_animations.take(oldest)) {
                delete gone->movie;
                delete gone;
            }
        }

        // Checked already, off the GUI thread, by the decode that set Entry::animated.
        playing = new Animation;
        playing->source = base64Source;
        playing->movie = new PictureMovie(QByteArray::fromBase64(base64Source.toLatin1()), this);
        connect(playing->movie, &PictureMovie::frameChanged, this, [this, key] {
            m_advanced.insert(key);
            if (!m_frameTimer->isActive()) m_frameTimer->start();
        });
        playing->movie->start();
        if (!m_sweepTimer->isActive()) m_sweepTimer->start();
    }
    playing->lastShownMs = m_clock.elapsed();

    const int frameNumber = playing->movie->frameNumber();
    QPair<int, QPixmap>& frame = playing->frames[size];
    if (frame.second.isNull() || frame.first != frameNumber) {
        const QImage image = playing->movie->currentImage();
        if (image.isNull()) return QPixmap();
        frame = { frameNumber, QPixmap::fromImage(maskToCircle(image, size)) };
    }
    return frame.second;
}

void AvatarCache::sweepAnimations() {
    const qint64 now = m_clock.elapsed();
    for (auto it = m_animations.begin(); it != m_animations.end();) {
        Animation* a = it.value();
        if (!a || now - a->lastShownMs > kAnimationIdleMs) {
            if (a) { delete a->movie; delete a; }
            it = m_animations.erase(it);
        } else {
            ++it;
        }
    }

    if (m_animations.isEmpty()) m_sweepTimer->stop();
}

void AvatarCache::requestDecode(const QString& cacheKey, const QString& key,
                    const QString& base64Source, int size) {
    if (base64Source.isEmpty()) {
        m_cache.insert(cacheKey, new Entry{base64Source, QPixmap(), false}, 1);
        return;
    }

    if (m_pending.contains(cacheKey)) return; // already decoding this exact key+source+size
    m_pending.insert(cacheKey);

    auto* watcher = new QFutureWatcher<Decoded>(this);
    connect(watcher, &QFutureWatcher<Decoded>::finished, this,
            [this, watcher, cacheKey, key, base64Source]() {
        const Decoded decoded = watcher->result();
        watcher->deleteLater();
        m_pending.remove(cacheKey);

        QPixmap pixmap = QPixmap::fromImage(decoded.masked);
        const int cost = qMax(pixmap.width() * pixmap.height() * 4, 1);
        m_cache.insert(cacheKey, new Entry{base64Source, pixmap, decoded.animated}, cost);
        emit avatarReady(key);
    });

    watcher->setFuture(QtConcurrent::run([base64Source, size]() {
        return decodeAndMask(base64Source, size);
    }));
}

QImage AvatarCache::decodeUntrusted(const QByteArray& bytes) {
    if (bytes.isEmpty()) return QImage();

    // An animated avatar or banner: its first frame, under the limits every
    // animation is held to, on a canvas no picture is stored larger than.
    namespace ImagePrep = synapsys::utils::ImagePrep;
    if (ImagePrep::sniff(bytes) == QLatin1String("gif")) {
        const QSize canvas = ImagePrep::imageSize(bytes, QStringLiteral("gif"));
        if (!canvas.isValid() || canvas.width() > PictureMovie::kMaxCanvas || canvas.height() > PictureMovie::kMaxCanvas)
            return QImage();
        return ImagePrep::decode(bytes, QStringLiteral("gif"));
    }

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

AvatarCache::Decoded AvatarCache::decodeAndMask(const QString& base64Source, int size) {
    const QByteArray bytes = QByteArray::fromBase64(base64Source.toUtf8());
    Decoded out;
    const QImage img = decodeUntrusted(bytes);
    if (img.isNull()) return out;
    out.masked = maskToCircle(img, size);
    out.animated = PictureMovie::playable(bytes);
    return out;
}

QImage AvatarCache::maskToCircle(const QImage& img, int size) {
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
