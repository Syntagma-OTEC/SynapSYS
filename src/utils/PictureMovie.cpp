#include "PictureMovie.h"

#include "ImagePrep.h"

#include <QMovie>

namespace ImagePrep = synapsys::utils::ImagePrep;

bool PictureMovie::playable(const QByteArray& gif) {
    if (ImagePrep::sniff(gif) != QLatin1String("gif")) return false;

    const QSize canvas = ImagePrep::imageSize(gif, QStringLiteral("gif"));
    if (!canvas.isValid() || canvas.width() > kMaxCanvas || canvas.height() > kMaxCanvas) return false;

    // decode() holds the frame count and the pixels against the animation
    // limits, and refuses the whole of one that is over them.
    return ImagePrep::isAnimated(gif, QStringLiteral("gif"))
        && !ImagePrep::decode(gif, QStringLiteral("gif"), QSize(64, 64)).isNull();
}

bool PictureMovie::decodable(const QByteArray& gif, int maxCanvas) {
    if (ImagePrep::sniff(gif) != QLatin1String("gif")) return false;

    const QSize canvas = ImagePrep::imageSize(gif, QStringLiteral("gif"));
    if (!canvas.isValid() || (maxCanvas > 0 && (canvas.width() > maxCanvas || canvas.height() > maxCanvas))) return false;

    // decode() refuses one over the animation limits, its first frame included.
    return !ImagePrep::decode(gif, QStringLiteral("gif"), QSize(64, 64)).isNull();
}

PictureMovie::PictureMovie(const QByteArray& gif, QObject* parent)
    : QObject(parent), bytes_(gif) {
    buffer_.setData(bytes_);
    buffer_.open(QIODevice::ReadOnly);

    movie_ = new QMovie(&buffer_, "gif", this);
    // Pinned to the one decoder, and nothing kept: frames are made as they show.
    movie_->setCacheMode(QMovie::CacheNone);
    connect(movie_, &QMovie::frameChanged, this, &PictureMovie::frameChanged);
}

void PictureMovie::start() {
    if (movie_->state() == QMovie::Paused) movie_->setPaused(false);
    else if (movie_->state() == QMovie::NotRunning) movie_->start();
}

void PictureMovie::stop() {
    if (movie_->state() == QMovie::Running) movie_->setPaused(true);
}

QImage PictureMovie::currentImage() const {
    return movie_->currentImage();
}

int PictureMovie::frameNumber() const {
    return movie_->currentFrameNumber();
}
