/**
 * @file RingSound.cpp
 * @brief Implementation of RingSound.h.
 */

#include "RingSound.h"
#include "SoundBank.h"
#include "src/utils/SoundPrefs.h"

#include <QAudioDevice>
#include <QSoundEffect>

namespace synapsys::ui {

RingSound::RingSound(QObject* parent) : QObject(parent) {}

void RingSound::start() {
    using utils::SoundPrefs::VoiceGroup;
    if (utils::SoundPrefs::volume() == 0 || !utils::SoundPrefs::enabled(VoiceGroup::Ring)) return;

    // Made on the first ring, as the bank is on its first sound: a device that never rings never opens its audio.
    if (!effect_) {
        effect_ = new QSoundEffect(this);
        effect_->setSource(SoundBank::source(Cue::IncomingCall));
        effect_->setLoopCount(QSoundEffect::Infinite);
    }

    // The speakers the calls use.
    const QAudioDevice device = SoundBank::callSpeakers();
    if (effect_->audioDevice() != device) effect_->setAudioDevice(device);
    effect_->setVolume(float(utils::SoundPrefs::volume()) / 100.0f);
    SoundBank::start(effect_);
}

void RingSound::stop() {
    if (effect_) SoundBank::stop(effect_);
}

bool RingSound::ringing() const {
    return effect_ && effect_->isPlaying();
}
}
