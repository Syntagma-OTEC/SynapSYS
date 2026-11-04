#include "AudioProbe.h"

#include "AudioSource.h"

#include <QFile>
#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>

namespace synapsys::utils {

AudioProbe::AudioProbe(const QString& path, QObject* parent) : QObject(parent) {
    file_ = new QFile(path, this);
    player_ = new QMediaPlayer(this);
    timeout_ = new QTimer(this);
    timeout_->setSingleShot(true);

    connect(player_, &QMediaPlayer::durationChanged, this, [this](qint64 d) { duration_ = d; });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if (s == QMediaPlayer::LoadedMedia) finish(true);
        if (s == QMediaPlayer::InvalidMedia) finish(false);
    });
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error e, const QString&) {
        if (e != QMediaPlayer::NoError) finish(false);
    });
    connect(timeout_, &QTimer::timeout, this, [this] { finish(false); });

    // What receivers will refuse is refused here, before the backend sees it.
    const AudioSource::Opened opened = file_->open(QIODevice::ReadOnly) ? AudioSource::open(file_, this) : AudioSource::Opened{};
    if (!opened.device) {
        QMetaObject::invokeMethod(this, [this] { finish(false); }, Qt::QueuedConnection);
        return;
    }
    player_->setSourceDevice(opened.device, QUrl(opened.hint));
    timeout_->start(kTimeoutMs);
}

AudioProbe::~AudioProbe() {
    // The player reads on its own thread; it lets go before the file does.
    player_->stop();
    player_->setSourceDevice(nullptr);
}

void AudioProbe::finish(bool ok) {
    if (done_) return;

    done_ = true;
    timeout_->stop();
    player_->stop();
    emit finished(ok, ok ? duration_ : 0);
    deleteLater();
}

}
