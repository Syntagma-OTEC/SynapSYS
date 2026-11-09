/**
 * @file NotificationSound.cpp
 * @brief Implementation of NotificationSound.h.
 * @author SashexSRB
 */

#include "NotificationSound.h"
#include "SoundBank.h"

#include <QCoreApplication>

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
    last_.start();
    SoundBank::shared().play(Cue::NotificationBeep, false);
}
}
