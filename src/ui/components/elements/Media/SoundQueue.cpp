#include "SoundQueue.h"

#include "src/ui/components/dialogs/VideoPlayerDialog.h"
#include "src/ui/components/elements/Attachments/VideoPlayer.h"
#include "src/store/AttachmentFiles.h"
#include "src/store/AttachmentImages.h"
#include "src/utils/AudioSource.h"
#include "src/utils/MediaFocus.h"

#include <QAudioOutput>
#include <QCoreApplication>
#include <QIODevice>
#include <QMediaPlayer>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>

#include <algorithm>
#include <memory>

using synapsys::utils::AttachmentFiles;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("MediaDock", key); }

    /** @brief Every queue there is, for stopAll(). */
    QList<QPointer<SoundQueue>>& allQueues() {
        static QList<QPointer<SoundQueue>> queues;
        return queues;
    }
}

SoundQueue::SoundQueue(QWidget* window, QObject* parent) : QObject(parent), window_(window) {
    allQueues().append(this);

    player_ = new QMediaPlayer(this);
    audio_ = new QAudioOutput(this);
    player_->setAudioOutput(audio_);
    volume_ = std::clamp(QSettings().value(QStringLiteral("player/volume"), 80).toInt(), 0, 100);
    audio_->setVolume(volume_ / 100.0f);

    connect(player_, &QMediaPlayer::playbackStateChanged, this, [this](QMediaPlayer::PlaybackState s) {
        if (s == QMediaPlayer::PlayingState) synapsys::utils::MediaFocus::instance().claim(this);
        emit playingChanged(s == QMediaPlayer::PlayingState);
        emit changed();
    });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        // A picture a file carries is never decoded: only its sound is played.
        if (s == QMediaPlayer::LoadedMedia) {
            player_->setActiveVideoTrack(-1);
            player_->setActiveSubtitleTrack(-1);
        }
        if (s == QMediaPlayer::EndOfMedia) ended();
    });
    connect(player_, &QMediaPlayer::durationChanged, this, &SoundQueue::durationChanged);
    connect(player_, &QMediaPlayer::positionChanged, this, &SoundQueue::positionChanged);
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error e, const QString&) {
        if (e != QMediaPlayer::NoError) {
            release();
            setStatus(text("label.dockCannotPlay"));
        }
    });

    // One thing plays at a time: a video starting pauses the sound.
    connect(&synapsys::utils::MediaFocus::instance(), &synapsys::utils::MediaFocus::claimed, this, [this](QObject* who) {
        if (who != this && player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
    });

    connect(&AttachmentFiles::instance(), &AttachmentFiles::changed, this, [this](const QString& id) {
        if (!started_ && current() && !current()->video && current()->file.id == id) startSound();
    });
    connect(&synapsys::utils::AttachmentImages::instance(), &synapsys::utils::AttachmentImages::changed, this, [this](const QString& id) {
        if (current() && current()->picture.id == id) emit changed();
    });
}

SoundQueue::~SoundQueue() {
    allQueues().removeAll(this);
    release();
}

void SoundQueue::stopAll() {
    const QList<QPointer<SoundQueue>> queues = allQueues();
    for (const QPointer<SoundQueue>& q : queues)
        if (q) q->stop();
}

void SoundQueue::play(const QVector<Entry>& queue, int index, bool shuffle) {
    if (index < 0 || index >= queue.size()) return;

    release();
    given_ = queue;
    queue_ = queue;
    index_ = index;
    shuffled_ = false;
    if (shuffle) setShuffle(true);

    // Started from where it is shown, so not away from it: a video among the first is not skipped for the flag of what
    // played before. The controller places it again once it plays, and moves on if it is away after all.
    away_ = false;

    // Away from a video's channel, the first that may play.
    const int playable = playableFrom(index_, 1);
    if (playable < 0) {
        stop();
        return;
    }
    index_ = playable;
    startCurrent();
}

void SoundQueue::togglePause() {
    if (!current()) return;

    if (!started_) {
        startCurrent();
        return;
    }
    if (player_->playbackState() == QMediaPlayer::PlayingState) player_->pause();
    else player_->play();
}

void SoundQueue::stop() {
    const bool had = current() != nullptr;
    release();
    queue_.clear();
    given_.clear();
    index_ = -1;
    shuffled_ = false;
    loop_ = Loop::Off;
    status_.clear();
    if (had) emit currentChanged(QString());
    emit changed();
}

void SoundQueue::next() {
    const int to = playableFrom(index_ + 1, 1);
    if (to < 0) {
        stop();
        return;
    }
    release();
    index_ = to;
    startCurrent();
}

void SoundQueue::ended() {
    // The same one again: a sound from its start, a video in a window of its own once more.
    if (loop_ == Loop::One && current() && !(away_ && current()->video)) {
        if (started_ && !videoWindow_ && !current()->video) {
            player_->setPosition(0);
            player_->play();
            return;
        }
        release();
        startCurrent();
        return;
    }

    // The queue from its start, once it has played to its end.
    if (loop_ == Loop::All && playableFrom(index_ + 1, 1) < 0) {
        const int first = playableFrom(0, 1);
        if (first >= 0) {
            release();
            index_ = first;
            startCurrent();
            return;
        }
    }
    next();
}

void SoundQueue::cycleLoop() {
    loop_ = loop_ == Loop::Off ? Loop::All : loop_ == Loop::All ? Loop::One : Loop::Off;
    emit changed();
}

void SoundQueue::previous() {
    // A sound some way in starts again; at its start, the one before.
    if (started_ && !videoWindow_ && player_->position() > 3000) {
        player_->setPosition(0);
        return;
    }
    const int to = playableFrom(index_ - 1, -1);
    if (to < 0) {
        if (started_ && !videoWindow_) player_->setPosition(0);
        return;
    }
    release();
    index_ = to;
    startCurrent();
}

void SoundQueue::seek(qint64 ms) {
    if (started_ && !videoWindow_) player_->setPosition(ms);
}

void SoundQueue::setVolume(int volume) {
    volume_ = std::clamp(volume, 0, 100);
    audio_->setVolume(volume_ / 100.0f);
    QSettings().setValue(QStringLiteral("player/volume"), volume_);
}

void SoundQueue::setShuffle(bool on) {
    if (on == shuffled_ || queue_.isEmpty()) return;
    shuffled_ = on;

    const QString playing = currentItemId();
    if (on) {
        // What plays first, the rest in an order of chance.
        QVector<Entry> rest;
        Entry first = queue_.at(std::max(0, index_));
        for (int i = 0; i < queue_.size(); ++i)
            if (i != index_) rest.append(queue_.at(i));
        for (int i = int(rest.size()) - 1; i > 0; --i) std::swap(rest[i], rest[int(QRandomGenerator::global()->bounded(i + 1))]);
        queue_ = QVector<Entry>{ first } + rest;
        index_ = 0;
    } else {
        // The order given, at the one that plays.
        queue_ = given_;
        index_ = 0;
        for (int i = 0; i < queue_.size(); ++i)
            if (queue_.at(i).itemId == playing) index_ = i;
    }
    emit changed();
}

void SoundQueue::setAway(bool away) {
    if (away == away_) return;
    away_ = away;

    // A video does not go along: the one playing stops, and the queue goes on to the next sound.
    if (away_ && current() && current()->video) next();
    emit changed();
}

int SoundQueue::playableFrom(int index, int step) const {
    for (int i = index; i >= 0 && i < queue_.size(); i += step)
        if (!(away_ && queue_.at(i).video)) return i;
    return -1;
}

bool SoundQueue::isPlaying() const {
    return player_->playbackState() == QMediaPlayer::PlayingState || videoWindow_;
}

qint64 SoundQueue::position() const {
    return started_ && !videoWindow_ ? player_->position() : 0;
}

qint64 SoundQueue::duration() const {
    if (player_->duration() > 0 && !videoWindow_) return player_->duration();
    return current() ? current()->file.durationMs : 0;
}

void SoundQueue::setStatus(const QString& status) {
    status_ = status;
    emit changed();
}

void SoundQueue::startCurrent() {
    const Entry* entry = current();
    if (!entry) return;
    status_.clear();
    emit currentChanged(entry->itemId);
    emit changed();

    if (!entry->video) {
        AttachmentFiles::instance().fetch(entry->file, entry->dm);
        startSound();
        return;
    }

    // A video plays in a window of its own; the queue goes on when it ends there.
    auto* window = new VideoPlayerDialog(entry->file, entry->picture, entry->dm, window_);
    videoWindow_ = window;
    started_ = true;
    const QString id = entry->itemId;
    auto ended = std::make_shared<bool>(false);
    if (VideoPlayer* player = window->player())
        connect(player, &VideoPlayer::ended, this, [this, window, ended] {
            if (videoWindow_ != window) return;
            *ended = true;
            videoWindow_ = nullptr;
            window->close();
            this->ended();
        });
    // Closed before its end, by whoever watches it: the queue stops there.
    connect(window, &QObject::destroyed, this, [this, id, ended] {
        if (!*ended && !videoWindow_ && currentItemId() == id) stop();
    });
    window->show();
    emit changed();
}

void SoundQueue::startSound() {
    // Once: a file already here says so while it is being fetched, and the fetch itself would start it again.
    const Entry* entry = current();
    if (!entry || started_) return;
    const AttachmentFiles::Status st = AttachmentFiles::instance().statusFor(entry->file, entry->dm);
    if (st.state == AttachmentFiles::State::Failed) {
        setStatus(QCoreApplication::translate("VideoPlayerDialog", "label.fileUnavailable"));
        return;
    }
    if (st.state != AttachmentFiles::State::Ready) {
        const int percent = st.total > 0 ? int(100 * st.received / st.total) : 0;
        setStatus(QCoreApplication::translate("VideoPlayerDialog", "label.fileDownloading").arg(percent));
        return;
    }

    // Played only if its own bytes say it is a sound; the player sees it without its tags. A reader left from a
    // start that failed goes first.
    release();
    reader_ = AttachmentFiles::instance().openReader(entry->file, entry->dm, this);
    const synapsys::utils::AudioSource::Opened opened = reader_ ? synapsys::utils::AudioSource::open(reader_, this)
                                                                : synapsys::utils::AudioSource::Opened{};
    if (!opened.device) {
        release();
        setStatus(text("label.dockNotASound"));
        return;
    }

    sound_ = opened.device;
    started_ = true;
    status_.clear();
    player_->setSourceDevice(sound_, QUrl(opened.hint));
    player_->play();
    emit changed();
}

void SoundQueue::release() {
    // The player reads on its own thread; it lets go before the file does.
    player_->stop();
    player_->setSourceDevice(nullptr);
    delete sound_;
    sound_ = nullptr;
    delete reader_;
    reader_ = nullptr;
    started_ = false;

    if (VideoPlayerDialog* window = videoWindow_) {
        videoWindow_ = nullptr;
        window->close();
    }
}
