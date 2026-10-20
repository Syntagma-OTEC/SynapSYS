/**
 * @file NotificationSound.cpp
 * @brief Implementation of NotificationSound.h.
 * @author SashexSRB
 */

#include "NotificationSound.h"

#include <QAudioOutput>
#include <QCoreApplication>
#include <QMediaPlayer>
#include <QUrl>

namespace synapsys::ui {

NotificationSound& NotificationSound::shared() {
    // Parented to the application, so it goes before the media backend does.
    static NotificationSound* sound = new NotificationSound(QCoreApplication::instance());
    return *sound;
}

NotificationSound::NotificationSound(QObject* parent) : QObject(parent) {}

bool NotificationSound::play(utils::SoundPrefs::Kind kind) {
    if (!utils::SoundPrefs::enabled(kind) || utils::SoundPrefs::volume() == 0) return false;
    if (last_.isValid() && last_.elapsed() < kMinGapMs) return false;

    start();
    return true;
}

void NotificationSound::test() {
    start();
}

void NotificationSound::start() {
    // Made on the first sound, not at start: a device that never plays one never opens its audio.
    if (!player_) {
        output_ = new QAudioOutput(this);
        player_ = new QMediaPlayer(this);
        player_->setAudioOutput(output_);
        player_->setSource(QUrl(QStringLiteral("qrc:/sounds/assets/beep.mp3")));
    }

    last_.start();
    output_->setVolume(static_cast<float>(utils::SoundPrefs::volume()) / 100.0f);
    player_->stop();
    player_->play();
}

}
