#include "VideoPublisher.h"

#include <livekit/livekit.h>

#include <QCamera>
#include <QCameraDevice>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QMediaDevices>
#include <QScreen>
#include <QScreenCapture>
#include <QVideoFrameFormat>
#include <QVideoSink>
#include <QWindowCapture>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>

using synapsys::voice::lk::VideoPublisher;

namespace {
    /** @brief How often this device's own tile gets a new picture, and how wide it is at most. */
    constexpr int kPreviewEveryMs = 200;
    constexpr int kPreviewWidth = 480;

    struct Packed {
        int width = 0;
        int height = 0;
        livekit::VideoBufferType type = livekit::VideoBufferType::RGBA;
        std::vector<std::uint8_t> data;
    };

    /** @return @p source scaled down into @p box, even on both sides (I420 wants that). */
    QSize targetSize(QSize source, const QSize& box) {
        if (source.width() > box.width() || source.height() > box.height()) source = source.scaled(box, Qt::KeepAspectRatio);
        return QSize(source.width() & ~1, source.height() & ~1);
    }

    void copyRows(std::vector<std::uint8_t>& out, const uchar* src, int srcStride, int rowBytes, int rows) {
        const std::size_t start = out.size();
        out.resize(start + std::size_t(rowBytes) * std::size_t(rows));
        for (int y = 0; y < rows; ++y)
            std::memcpy(out.data() + start + std::size_t(y) * std::size_t(rowBytes), src + qsizetype(y) * srcStride, std::size_t(rowBytes));
    }

    /**
     * @brief Packs a captured frame for the SDK with as little work as possible.
     *
     * 32-bit RGB and YUV frames are copied as they are (the SDK makes I420 of
     * them itself); only frames that must shrink are scaled. toImage() is the
     * last resort: it goes through Qt's rendering and costs a lot without a GPU.
     */
    bool pack(QVideoFrame frame, const QSize& box, Packed& out) {
        using PF = QVideoFrameFormat::PixelFormat;
        const QSize size = targetSize(frame.size(), box);
        if (size.isEmpty()) return false;

        if (frame.map(QVideoFrame::ReadOnly)) {
            const PF pf = frame.pixelFormat();
            const bool needsScale = size != QSize(frame.width() & ~1, frame.height() & ~1);
            const uchar* bits = frame.bits(0);
            const int stride = frame.bytesPerLine(0);

            std::optional<livekit::VideoBufferType> rgb;
            QImage::Format view = QImage::Format_Invalid;
            switch (pf) {
                case PF::Format_BGRA8888:
                case PF::Format_BGRA8888_Premultiplied: rgb = livekit::VideoBufferType::BGRA; view = QImage::Format_ARGB32; break;
                case PF::Format_BGRX8888:               rgb = livekit::VideoBufferType::BGRA; view = QImage::Format_RGB32; break;
                case PF::Format_RGBA8888:               rgb = livekit::VideoBufferType::RGBA; view = QImage::Format_RGBA8888; break;
                case PF::Format_RGBX8888:               rgb = livekit::VideoBufferType::RGBA; view = QImage::Format_RGBX8888; break;
                case PF::Format_ARGB8888:
                case PF::Format_ARGB8888_Premultiplied:
                case PF::Format_XRGB8888:               rgb = livekit::VideoBufferType::ARGB; break;
                case PF::Format_ABGR8888:
                case PF::Format_XBGR8888:               rgb = livekit::VideoBufferType::ABGR; break;
                default: break;
            }

            if (rgb && !needsScale) {
                out = { size.width(), size.height(), *rgb, {} };
                copyRows(out.data, bits, stride, size.width() * 4, size.height());
                frame.unmap();
                return true;
            }
            if (rgb && view != QImage::Format_Invalid) {
                const QImage scaled = QImage(bits, frame.width(), frame.height(), stride, view)
                                          .scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                          .convertToFormat(QImage::Format_RGBA8888);
                frame.unmap();
                out = { size.width(), size.height(), livekit::VideoBufferType::RGBA, {} };
                copyRows(out.data, scaled.constBits(), int(scaled.bytesPerLine()), size.width() * 4, size.height());
                return true;
            }
            if ((pf == PF::Format_NV12 || pf == PF::Format_YUV420P) && !needsScale) {
                const int w = size.width();
                const int h = size.height();
                if (pf == PF::Format_NV12) {
                    out = { w, h, livekit::VideoBufferType::NV12, {} };
                    copyRows(out.data, frame.bits(0), frame.bytesPerLine(0), w, h);
                    copyRows(out.data, frame.bits(1), frame.bytesPerLine(1), w, h / 2);
                } else {
                    out = { w, h, livekit::VideoBufferType::I420, {} };
                    copyRows(out.data, frame.bits(0), frame.bytesPerLine(0), w, h);
                    copyRows(out.data, frame.bits(1), frame.bytesPerLine(1), w / 2, h / 2);
                    copyRows(out.data, frame.bits(2), frame.bytesPerLine(2), w / 2, h / 2);
                }
                frame.unmap();
                return true;
            }
            frame.unmap();
        }

        QImage image = frame.toImage();
        if (image.isNull()) return false;
        if (image.size() != size) image = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        image.convertTo(QImage::Format_RGBA8888);
        out = { size.width(), size.height(), livekit::VideoBufferType::RGBA, {} };
        copyRows(out.data, image.constBits(), int(image.bytesPerLine()), size.width() * 4, size.height());
        return true;
    }

    /** @return This device's own small picture of a packed frame; null for YUV, which goes through Qt instead. */
    QImage previewOf(const Packed& p) {
        QImage::Format format = QImage::Format_Invalid;
        switch (p.type) {
            case livekit::VideoBufferType::RGBA: format = QImage::Format_RGBA8888; break;
            case livekit::VideoBufferType::BGRA: format = QImage::Format_ARGB32; break;
            default: return {};
        }
        const QImage view(p.data.data(), p.width, p.height, p.width * 4, format);
        return view.width() > kPreviewWidth ? view.scaledToWidth(kPreviewWidth, Qt::SmoothTransformation) : view.copy();
    }

    /** @return The camera format closest to @p quality without going over it. */
    QCameraFormat bestFormat(const QCameraDevice& device, const synapsys::voice::VideoQuality& quality) {
        QCameraFormat best;
        auto score = [&](const QCameraFormat& f) {
            const QSize r = f.resolution();
            if (r.width() > quality.box.width() || r.height() > quality.box.height()) return -1.0;
            return double(r.width()) * r.height() * 1000.0 + std::min<double>(f.maxFrameRate(), quality.fps);
        };
        for (const QCameraFormat& f : device.videoFormats())
            if (score(f) > score(best)) best = f;
        return best;
    }
}

VideoPublisher::VideoPublisher(VideoKind kind, VideoFrames* frames, QObject* parent)
    : QObject(parent), kind_(kind), frames_(frames) {}

VideoPublisher::~VideoPublisher() {
    stop();
}

void VideoPublisher::start(const VideoSource& source, const VideoQuality& quality) {
    stop();
    quality_ = quality;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = false;
        hasFrame_ = false;
        latest_ = QVideoFrame();
    }

    // Frames reach the pump straight from Qt's thread.
    sink_ = new QVideoSink(this);
    connect(sink_, &QVideoSink::videoFrameChanged, this, &VideoPublisher::onFrame, Qt::DirectConnection);
    session_.setVideoSink(sink_);

    auto onError = [this](const QString& what) {
        QMetaObject::invokeMethod(this, [this, what] {
            if (!active_) return;
            stop();
            emit failed(what);
        }, Qt::QueuedConnection);
    };

    switch (source.kind) {
        case VideoSource::Kind::Screen: {
            const QList<QScreen*> screens = QGuiApplication::screens();
            screenCapture_ = new QScreenCapture(this);
            connect(screenCapture_, &QScreenCapture::errorOccurred, this, [onError](QScreenCapture::Error, const QString& t) { onError(t); });
            if (source.screen >= 0 && source.screen < screens.size()) screenCapture_->setScreen(screens[source.screen]);
            session_.setScreenCapture(screenCapture_);
            screenCapture_->setActive(true);
            break;
        }
        case VideoSource::Kind::Window:
            windowCapture_ = new QWindowCapture(this);
            connect(windowCapture_, &QWindowCapture::errorOccurred, this, [onError](QWindowCapture::Error, const QString& t) { onError(t); });
            windowCapture_->setWindow(source.window);
            session_.setWindowCapture(windowCapture_);
            windowCapture_->setActive(true);
            break;
        case VideoSource::Kind::Camera: {
            QCameraDevice device = QMediaDevices::defaultVideoInput();
            for (const QCameraDevice& d : QMediaDevices::videoInputs())
                if (!source.camera.isEmpty() && d.id() == source.camera) device = d;
            camera_ = new QCamera(device, this);
            connect(camera_, &QCamera::errorOccurred, this, [onError](QCamera::Error, const QString& t) { onError(t); });
            if (const QCameraFormat f = bestFormat(device, quality); !f.isNull()) camera_->setCameraFormat(f);
            session_.setCamera(camera_);
            camera_->start();
            break;
        }
    }

    active_ = true;
    pump_ = std::thread([this] { pumpLoop(); });
}

void VideoPublisher::stop() {
    if (!active_) return;
    active_ = false;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    if (pump_.joinable()) pump_.join();

    if (screenCapture_) {
        screenCapture_->setActive(false);
        session_.setScreenCapture(nullptr);
        delete screenCapture_;
        screenCapture_ = nullptr;
    }
    if (windowCapture_) {
        windowCapture_->setActive(false);
        session_.setWindowCapture(nullptr);
        delete windowCapture_;
        windowCapture_ = nullptr;
    }
    if (camera_) {
        camera_->stop();
        session_.setCamera(nullptr);
        delete camera_;
        camera_ = nullptr;
    }
    session_.setVideoSink(nullptr);
    delete sink_;
    sink_ = nullptr;

    source_.reset();
    track_.reset();
    if (frames_) frames_->drop(0, kind_);
}

void VideoPublisher::onFrame(const QVideoFrame& frame) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        latest_ = frame;
        hasFrame_ = true;
    }
    wake_.notify_one();
}

void VideoPublisher::pumpLoop() {
    using Clock = std::chrono::steady_clock;
    const auto interval = std::chrono::microseconds(1'000'000 / std::max(1, quality_.fps));
    auto nextDue = Clock::now();
    QElapsedTimer clock;
    clock.start();
    qint64 lastPreview = -kPreviewEveryMs;

    for (;;) {
        QVideoFrame frame;
        {
            // Too early for the next frame: wait, then take whatever is newest.
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return hasFrame_ || stopping_; });
            if (stopping_) break;
            if (Clock::now() < nextDue && wake_.wait_until(lock, nextDue, [this] { return stopping_; })) break;
            frame = latest_;
            hasFrame_ = false;
        }
        nextDue = std::max(nextDue + interval, Clock::now());

        Packed packed;
        if (!pack(frame, quality_.box, packed)) continue;

        // This device's own tile, now and then.
        if (frames_ && clock.elapsed() - lastPreview >= kPreviewEveryMs) {
            lastPreview = clock.elapsed();
            QImage preview = previewOf(packed);
            if (preview.isNull()) {
                preview = frame.toImage();
                if (preview.width() > kPreviewWidth) preview = preview.scaledToWidth(kPreviewWidth, Qt::SmoothTransformation);
            }
            if (!preview.isNull()) frames_->offer(0, kind_, std::move(preview));
        }

        try {
            if (!source_) {
                source_ = std::make_shared<livekit::VideoSource>(packed.width, packed.height);
                track_ = livekit::LocalVideoTrack::createLocalVideoTrack(kind_ == VideoKind::Camera ? "camera" : "screen", source_);
                QMetaObject::invokeMethod(this, [this, track = track_] {
                    if (active_) emit trackReady(track);
                }, Qt::QueuedConnection);
            }
            const livekit::VideoFrame out(packed.width, packed.height, packed.type, std::move(packed.data));
            source_->captureFrame(out, clock.nsecsElapsed() / 1000);
        } catch (const std::exception& e) {
            const QString reason = QString::fromUtf8(e.what());
            QMetaObject::invokeMethod(this, [this, reason] {
                if (!active_) return;
                stop();
                emit failed(reason);
            }, Qt::QueuedConnection);
            break;
        }
    }
}
