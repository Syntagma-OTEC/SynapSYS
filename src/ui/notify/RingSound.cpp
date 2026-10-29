/**
 * @file RingSound.cpp
 * @brief Implementation of RingSound.h.
 */

#include "RingSound.h"

#include "src/utils/SoundPrefs.h"
#include "src/voice/VoiceSettings.h"

#include <QAudioDevice>
#include <QAudioOutput>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QUrl>

namespace synapsys::ui {

RingSound::RingSound(QObject* parent) : QObject(parent) {}

void RingSound::start() {
    if (utils::SoundPrefs::volume() == 0) return;

    // Made on the first ring, as the notification sound is: a device that never rings never opens its audio.
    if (!player_) {
        output_ = new QAudioOutput(this);
        player_ = new QMediaPlayer(this);
        player_->setAudioOutput(output_);
        player_->setSource(QUrl(QStringLiteral("qrc:/sounds/assets/ringtone.mp3")));
        player_->setLoops(QMediaPlayer::Infinite);
    }

    // The speakers the calls use.
    const QString wanted = voice::settings::options().outputDevice;
    QAudioDevice device = QMediaDevices::defaultAudioOutput();
    for (const QAudioDevice& d : QMediaDevices::audioOutputs())
        if (!wanted.isEmpty() && QString::fromLatin1(d.id()) == wanted) device = d;
    output_->setDevice(device);
    output_->setVolume(static_cast<float>(utils::SoundPrefs::volume()) / 100.0f);
    player_->stop();
    player_->play();
}

void RingSound::stop() {
    if (player_) player_->stop();
}

bool RingSound::ringing() const {
    return player_ && player_->playbackState() == QMediaPlayer::PlayingState;
}

}
