/**
 * @file SoundBank.cpp
 * @brief Implementation of SoundBank.h.
 * @author SashexSRB
 */

#include "SoundBank.h"
#include "src/prefs/SoundPrefs.h"
#include "src/prefs/VoiceSettings.h"

#include <QAudioDevice>
#include <QCoreApplication>
#include <QMediaDevices>
#include <QSoundEffect>

namespace synapsys::ui {

SoundBank& SoundBank::shared() {
    // Parented to the application, so it goes before the media backend does.
    static SoundBank* bank = new SoundBank(QCoreApplication::instance());
    return *bank;
}

SoundBank::SoundBank(QObject* parent) : QObject(parent) {
    // All of them now: they are small, and the first of each then starts at once.
    for (int i = 0; i < kCues; ++i) {
        auto* effect = new QSoundEffect(this);
        effect->setSource(source(Cue(i)));
        effects_[size_t(i)] = effect;
    }
}

QUrl SoundBank::source(Cue cue) {
    static const char* const names[kCues] = {
        "notification_beep", "incoming_call",
        "call_join_self", "call_join_other", "call_leave_self", "call_leave_other",
        "mute_self", "unmute_self", "deafen_other", "undeafen_other",
        "stream_start", "stream_other_joins", "stream_end"
    };
    return QUrl(QStringLiteral("qrc:/sounds/assets/sounds/%1.wav").arg(QLatin1String(names[int(cue)])));
}

QAudioDevice SoundBank::callSpeakers() {
    const QString wanted = voice::settings::options().outputDevice;
    if (!wanted.isEmpty()) {
        for (const QAudioDevice& device : QMediaDevices::audioOutputs())
            if (QString::fromLatin1(device.id()) == wanted) return device;
    }
    return QMediaDevices::defaultAudioOutput();
}

void SoundBank::play(Cue cue, bool callSpeakers) {
    const int volume = utils::SoundPrefs::volume();
    if (volume == 0) return;

    QSoundEffect* effect = effects_[size_t(cue)];
    const QAudioDevice device = callSpeakers ? SoundBank::callSpeakers() : QMediaDevices::defaultAudioOutput();

    // Set only when it changes: a new device makes the effect open its output again.
    if (effect->audioDevice() != device) effect->setAudioDevice(device);
    effect->setVolume(float(volume) / 100.0f);
    start(effect);
}

void SoundBank::start(QSoundEffect* effect) {
    stop(effect);
    if (effect->status() == QSoundEffect::Ready) {
        effect->play();
        return;
    }

    // Still reading its file: it plays once that is done, unless stopped first.
    auto* pending = new QObject(effect);
    pending->setObjectName(QStringLiteral("pendingPlay"));
    connect(effect, &QSoundEffect::statusChanged, pending, [effect, pending] {
        if (effect->status() == QSoundEffect::Loading) return;
        if (effect->status() == QSoundEffect::Ready) effect->play();
        pending->deleteLater();
    });
}

void SoundBank::stop(QSoundEffect* effect) {
    qDeleteAll(effect->findChildren<QObject*>(QStringLiteral("pendingPlay"), Qt::FindDirectChildrenOnly));
    effect->stop();
}
}
