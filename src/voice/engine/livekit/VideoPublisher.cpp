#include "VideoPublisher.h"

#include "src/voice/capture/x11/ScreenCrop.h"
#include "src/voice/capture/x11/X11WindowGrabber.h"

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
#include <vector>

using synapsys::voice::lk::VideoPublisher;

namespace {
    /** @brief How wide this device's own tile's picture is at most: every frame that goes out, as sharp. */
    constexpr int kPreviewWidth = 1920;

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
    bool pack(QVideoFrame frame, const QSize& box, const QRect& crop, Packed& out) {
        using PF = QVideoFrameFormat::PixelFormat;
        const QRect part = crop.isEmpty() ? QRect(QPoint(0, 0), frame.size()) : crop;
        const QSize size = targetSize(part.size(), box);
        if (size.isEmpty()) return false;

        if (frame.map(QVideoFrame::ReadOnly)) {
            const PF pf = frame.pixelFormat();
            const bool needsScale = size != QSize(part.width() & ~1, part.height() & ~1);
            const int stride = frame.bytesPerLine(0);
            const uchar* bits = frame.bits(0) + qsizetype(part.y()) * stride + qsizetype(part.x()) * 4;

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
                const QImage scaled = QImage(bits, part.width(), part.height(), stride, view)
                                          .scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                          .convertToFormat(QImage::Format_RGBA8888);
                frame.unmap();
                out = { size.width(), size.height(), livekit::VideoBufferType::RGBA, {} };
                copyRows(out.data, scaled.constBits(), int(scaled.bytesPerLine()), size.width() * 4, size.height());
                return true;
            }
            if ((pf == PF::Format_NV12 || pf == PF::Format_YUV420P) && !needsScale && crop.isEmpty()) {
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
        if (!crop.isEmpty()) image = image.copy(part);
        if (image.size() != size) image = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        image.convertTo(QImage::Format_RGBA8888);
        out = { size.width(), size.height(), livekit::VideoBufferType::RGBA, {} };
        copyRows(out.data, image.constBits(), int(image.bytesPerLine()), size.width() * 4, size.height());
        return true;
    }

    /** @brief Packs a window's picture as X11 gives it (32-bit B, G, R, X in memory); scaled only to fit @p box. */
    bool packImage(const QImage& view, const QSize& box, Packed& out) {
        const QSize size = targetSize(view.size(), box);
        if (size.isEmpty()) return false;

        if (size == QSize(view.width() & ~1, view.height() & ~1)) {
            out = { size.width(), size.height(), livekit::VideoBufferType::BGRA, {} };
            copyRows(out.data, view.constBits(), int(view.bytesPerLine()), size.width() * 4, size.height());
            return true;
        }
        const QImage scaled = view.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGBA8888);
        out = { size.width(), size.height(), livekit::VideoBufferType::RGBA, {} };
        copyRows(out.data, scaled.constBits(), int(scaled.bytesPerLine()), size.width() * 4, size.height());
        return true;
    }

    /** @return This device's own picture of a packed frame; null for YUV, which goes through Qt instead. */
    QImage previewOf(const Packed& p) {
        QImage::Format format = QImage::Format_Invalid;
        switch (p.type) {
            case livekit::VideoBufferType::RGBA: format = QImage::Format_RGBA8888; break;
            case livekit::VideoBufferType::BGRA: format = QImage::Format_RGB32; break;  // X11 leaves the fourth byte unset.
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
    begin(source);
}

void VideoPublisher::switchTo(const VideoSource& source) {
    if (!active_) return;

    // The track and its source stay: only what feeds them changes, so viewers see no gap.
    stopCapture();
    begin(source);
}

void VideoPublisher::begin(const VideoSource& source) {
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
            // On X11 the capture is the whole desktop whichever screen is asked for (and fails for any
            // but the first): the first is asked for, and each frame cut to the chosen one.
            const QList<QScreen*> screens = QGuiApplication::screens();
            QScreen* chosen = screens.value(source.screen, QGuiApplication::primaryScreen());
            const bool x11 = QGuiApplication::platformName() == QLatin1String("xcb");
            cropScreen_ = x11 && chosen && screens.size() > 1;
            if (cropScreen_) {
                screenGeometry_ = chosen->geometry();
                desktopGeometry_ = chosen->virtualGeometry();
                screenRatio_ = chosen->devicePixelRatio();
            }
            screenCapture_ = new QScreenCapture(this);
            connect(screenCapture_, &QScreenCapture::errorOccurred, this, [onError](QScreenCapture::Error, const QString& t) { onError(t); });
            if (chosen) screenCapture_->setScreen(x11 ? screens.first() : chosen);
            session_.setScreenCapture(screenCapture_);
            screenCapture_->setActive(true);
            break;
        }
        case VideoSource::Kind::Window:
            // An X11 window from the window manager's list is read by the pump itself: Qt's capture
            // reads the screen, so a covered window would show whatever covers it.
            if (source.nativeWindow != 0 && X11WindowGrabber::supported()) {
                nativeWindow_ = source.nativeWindow;
                break;
            }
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
            if (const QCameraFormat f = bestFormat(device, quality_); !f.isNull()) camera_->setCameraFormat(f);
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
    stopCapture();
    source_.reset();
    track_.reset();
    if (frames_) frames_->drop(0, kind_);
}

void VideoPublisher::stopCapture() {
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
    nativeWindow_ = 0;
    cropScreen_ = false;
    if (camera_) {
        camera_->stop();
        session_.setCamera(nullptr);
        delete camera_;
        camera_ = nullptr;
    }
    session_.setVideoSink(nullptr);
    delete sink_;
    sink_ = nullptr;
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
    auto fail = [this](const QString& reason) {
        QMetaObject::invokeMethod(this, [this, reason] {
            if (!active_) return;
            stop();
            emit failed(reason);
        }, Qt::QueuedConnection);
    };

    // An X11 window is read here, at the chosen rate, on a connection of the pump's own.
    std::unique_ptr<X11WindowGrabber> grabber;
    if (nativeWindow_ != 0) {
        grabber = std::make_unique<X11WindowGrabber>(nativeWindow_);
        QString why;
        if (!grabber->open(&why)) {
            fail(why);
            return;
        }
    }

    for (;;) {
        QVideoFrame frame;
        QImage still;
        if (grabber) {
            // A window not shown for now (another workspace) sends nothing until it is shown again.
            {
                std::unique_lock<std::mutex> lock(mutex_);
                if (wake_.wait_until(lock, nextDue, [this] { return stopping_; })) break;
            }
            nextDue = std::max(nextDue + interval, Clock::now());
            still = grabber->grab();
            if (still.isNull()) {
                if (!grabber->gone()) continue;
                fail(QStringLiteral("the window was closed"));
                break;
            }
        } else {
            // Too early for the next frame: wait, then take whatever is newest.
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return hasFrame_ || stopping_; });
            if (stopping_) break;
            if (Clock::now() < nextDue && wake_.wait_until(lock, nextDue, [this] { return stopping_; })) break;
            frame = latest_;
            hasFrame_ = false;
            lock.unlock();
            nextDue = std::max(nextDue + interval, Clock::now());
        }

        Packed packed;
        QRect crop;
        if (grabber) {
            if (!packImage(still, quality_.box, packed)) continue;
        } else {
            crop = cropScreen_ ? synapsys::voice::screenCrop(frame.size(), screenGeometry_, desktopGeometry_, screenRatio_) : QRect();
            if (!pack(frame, quality_.box, crop, packed)) continue;
        }

        // This device's own tile: every frame that goes out.
        if (frames_) {
            QImage preview = previewOf(packed);
            if (preview.isNull() && !grabber) {
                preview = frame.toImage();
                if (!crop.isEmpty()) preview = preview.copy(crop);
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
            fail(QString::fromUtf8(e.what()));
            break;
        }
    }
}
