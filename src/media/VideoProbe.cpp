#include "VideoProbe.h"

#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>
#include <QVideoFrame>
#include <QVideoSink>

namespace synapsys::utils {

namespace {
    /** @brief The frame taken: a few in, past a black or blank first one. */
    constexpr int kFrameToTake = 3;

    /** @brief The poster's longest side. */
    constexpr int kPosterEdge = 1280;
}

VideoProbe::VideoProbe(const QString& path, QObject* parent) : QObject(parent) {
    player_ = new QMediaPlayer(this);
    sink_ = new QVideoSink(this);
    timeout_ = new QTimer(this);
    timeout_->setSingleShot(true);
    player_->setVideoSink(sink_);

    connect(sink_, &QVideoSink::videoFrameChanged, this, [this](const QVideoFrame& frame) {
        if (done_ || !frame.isValid()) return;

        result_.width = frame.size().width();
        result_.height = frame.size().height();

        // Every frame replaces the last, so a video only a frame long still has
        // one; a clip that ends sooner than the frame wanted ends the probe.
        const QImage image = frame.toImage();
        if (!image.isNull()) result_.poster = image;
        if (++frames_ >= kFrameToTake) finish(true);
    });
    connect(player_, &QMediaPlayer::durationChanged, this, [this](qint64 d) { result_.durationMs = d; });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if (s == QMediaPlayer::EndOfMedia) finish(!result_.poster.isNull());
        if (s == QMediaPlayer::InvalidMedia) finish(false);
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error e, const QString&) {
        if (e != QMediaPlayer::NoError) finish(false);
    });
    connect(timeout_, &QTimer::timeout, this, [this] { finish(!result_.poster.isNull()); });

    player_->setSource(QUrl::fromLocalFile(path));
    player_->play();
    timeout_->start(kTimeoutMs);
}

void VideoProbe::finish(bool ok) {
    if (done_) return;

    done_ = true;
    timeout_->stop();
    player_->stop();
    result_.ok = ok;

    if (!result_.poster.isNull() && std::max(result_.poster.width(), result_.poster.height()) > kPosterEdge)
        result_.poster = result_.poster.scaled(kPosterEdge, kPosterEdge, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    emit finished(result_);
    deleteLater();
}

}
