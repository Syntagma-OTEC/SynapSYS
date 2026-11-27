#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QMediaCaptureSession>
#include <QObject>
#include <QRect>
#include <QVideoFrame>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

class QCamera;
class QScreenCapture;
class QVideoSink;
class QWindowCapture;

namespace livekit {
    class LocalVideoTrack;
    class VideoSource;
}

namespace synapsys::voice::lk {

    /** @brief One picture this device sends: a screen, a window or a camera, captured by Qt. */
    class VideoPublisher : public QObject {
        Q_OBJECT

    public:
        VideoPublisher(VideoKind kind, VideoFrames* frames, QObject* parent = nullptr);
        ~VideoPublisher() override;

        /** @brief Starts capturing @p source, replacing anything captured before. */
        void start(const VideoSource& source, const VideoQuality& quality);

        /** @brief Shows @p source instead, on the same track at the same quality; nothing when not capturing. */
        void switchTo(const VideoSource& source);

        /** @brief Stops capturing; the track (if any) is the engine's to take down. */
        void stop();

        bool active() const { return active_; }
        VideoKind kind() const { return kind_; }
        const VideoQuality& quality() const { return quality_; }

    signals:
        /** @brief The first frame came: @p track carries every frame from now on. */
        void trackReady(std::shared_ptr<livekit::LocalVideoTrack> track);

        /** @brief The capture failed or ended on its own; stop() follows by itself. */
        void failed(const QString& reason);

    private:
        /** @brief Starts capturing @p source and the pump. */
        void begin(const VideoSource& source);
        /** @brief Stops the capture and the pump; the track and its source stay. */
        void stopCapture();
        void onFrame(const QVideoFrame& frame);
        void pumpLoop();

        VideoKind kind_;
        VideoFrames* frames_ = nullptr;
        VideoQuality quality_;
        bool active_ = false;

        QMediaCaptureSession session_;
        QScreenCapture* screenCapture_ = nullptr;
        QWindowCapture* windowCapture_ = nullptr;
        QCamera* camera_ = nullptr;
        quint64 nativeWindow_ = 0;     ///< An X11 window shared by its id, read on the pump (X11WindowGrabber).

        // A screen on X11: the capture is the whole desktop, cut to this screen (screenCrop()).
        QRect screenGeometry_;
        QRect desktopGeometry_;
        double screenRatio_ = 1.0;
        bool cropScreen_ = false;
        QVideoSink* sink_ = nullptr;

        std::shared_ptr<livekit::VideoSource> source_;      ///< The pump's only.
        std::shared_ptr<livekit::LocalVideoTrack> track_;   ///< Likewise.

        std::mutex mutex_;
        std::condition_variable wake_;
        QVideoFrame latest_;
        bool hasFrame_ = false;
        bool stopping_ = false;
        std::thread pump_;
    };

}
