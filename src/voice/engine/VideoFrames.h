#pragma once

#include <QHash>
#include <QImage>
#include <QMetaObject>
#include <QObject>

#include <atomic>
#include <mutex>

namespace synapsys::voice {

    /** @brief What a picture shows. */
    enum class VideoKind : quint8 { Screen = 0, Camera = 1 };

    /**
     * @class VideoFrames
     * @brief The newest picture of every video in a call, for whoever shows them.
     *
     * Written from the engine's reader and capture threads, read on the GUI
     * thread. Only the newest frame of each video is kept: a slow painter skips
     * frames instead of falling behind. However many frames arrive, updated()
     * is queued once until the GUI thread has taken it, so sixteen videos at
     * sixty frames cost one repaint per turn of the event loop, not hundreds.
     *
     * A video is known by its account and kind; this device's own pictures,
     * as they go out, are under account 0.
     */
    class VideoFrames : public QObject {
        Q_OBJECT

    public:
        using QObject::QObject;

        static quint64 key(quint64 userId, VideoKind kind) { return (userId << 1) | quint64(kind); }

        /** @brief The newest frame of a video; any thread. */
        void offer(quint64 userId, VideoKind kind, QImage frame) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                frames_.insert(key(userId, kind), std::move(frame));
            }
            if (!queued_.exchange(true))
                QMetaObject::invokeMethod(this, [this] {
                    queued_ = false;
                    emit updated();
                }, Qt::QueuedConnection);
        }

        /** @brief Forgets a video that ended; any thread. */
        void drop(quint64 userId, VideoKind kind) {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                frames_.remove(key(userId, kind));
            }
            if (!queued_.exchange(true))
                QMetaObject::invokeMethod(this, [this] {
                    queued_ = false;
                    emit updated();
                }, Qt::QueuedConnection);
        }

        /** @return The newest frame of a video; null when none came. */
        QImage latest(quint64 userId, VideoKind kind) const {
            std::lock_guard<std::mutex> lock(mutex_);
            return frames_.value(key(userId, kind));
        }

        void clear() {
            std::lock_guard<std::mutex> lock(mutex_);
            frames_.clear();
        }

    signals:
        /** @brief Some video has a new frame, or ended; at most once per turn of the event loop. */
        void updated();

    private:
        mutable std::mutex mutex_;
        QHash<quint64, QImage> frames_;
        std::atomic<bool> queued_{false};
    };

}
