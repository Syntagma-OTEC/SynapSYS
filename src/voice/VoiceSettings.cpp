#include "VoiceSettings.h"

#include <QSettings>

#include <algorithm>

namespace synapsys::voice::settings {

namespace {
    const QString kGroup = QStringLiteral("voice/");
    const QString kPeople = QStringLiteral("voice/people/");

    /** @brief A key from the settings file, as long as it is one key, or the default. */
    QKeySequence keyOr(const QString& name, const QKeySequence& fallback) {
        const QString stored = QSettings().value(kGroup + name).toString();
        if (stored.isEmpty() || stored.size() > 64) return fallback;

        const QKeySequence key = QKeySequence::fromString(stored, QKeySequence::PortableText);
        return key.count() == 1 ? key : fallback;
    }

    double numberIn(const QString& name, double fallback, double low, double high) {
        bool ok = false;
        const double v = QSettings().value(kGroup + name, fallback).toDouble(&ok);
        return ok && v >= low && v <= high ? v : fallback;
    }

    /** @brief One person's entry: their volume and Mute for me, as "gain,muted". */
    QString personKey(quint64 userId) {
        return kPeople + QString::number(userId);
    }

    void storePerson(quint64 userId, double gain, bool muted) {
        QSettings s;
        const QString key = personKey(userId);
        if (gain == 1.0 && !muted) {
            s.remove(key);
            return;
        }

        // A new person past the cap is not kept; those already kept still change.
        if (!s.contains(key) && peopleSet() >= kMaxPeopleKept) return;
        s.setValue(key, QStringLiteral("%1,%2").arg(gain, 0, 'f', 2).arg(muted ? 1 : 0));
    }

    void readPerson(quint64 userId, double& gain, bool& muted) {
        gain = 1.0;
        muted = false;
        const QStringList parts = QSettings().value(personKey(userId)).toString().split(QLatin1Char(','));
        if (parts.size() != 2) return;

        bool ok = false;
        const double g = parts[0].toDouble(&ok);
        if (ok && g >= 0.0 && g <= kMaxPeerGain) gain = g;
        muted = parts[1] == QLatin1String("1");
    }
}

VoiceOptions options() {
    const QSettings s;
    VoiceOptions o;
    o.inputDevice = s.value(kGroup + QStringLiteral("inputDevice")).toString().left(512);
    o.outputDevice = s.value(kGroup + QStringLiteral("outputDevice")).toString().left(512);
    o.inputGain = numberIn(QStringLiteral("inputGain"), 1.0, 0.0, 2.0);
    o.voiceActivity = !s.value(kGroup + QStringLiteral("pushToTalk"), false).toBool();
    o.activityThresholdDb = numberIn(QStringLiteral("threshold"), -50.0, -100.0, 0.0);
    o.echoCancellation = s.value(kGroup + QStringLiteral("echoCancellation"), true).toBool();
    o.noiseSuppression = s.value(kGroup + QStringLiteral("noiseSuppression"), true).toBool();
    o.autoGain = s.value(kGroup + QStringLiteral("autoGain"), true).toBool();
    return o;
}

void storeOptions(const VoiceOptions& o) {
    QSettings s;
    s.setValue(kGroup + QStringLiteral("inputDevice"), o.inputDevice.left(512));
    s.setValue(kGroup + QStringLiteral("outputDevice"), o.outputDevice.left(512));
    s.setValue(kGroup + QStringLiteral("inputGain"), std::clamp(o.inputGain, 0.0, 2.0));
    s.setValue(kGroup + QStringLiteral("pushToTalk"), !o.voiceActivity);
    s.setValue(kGroup + QStringLiteral("threshold"), std::clamp(o.activityThresholdDb, -100.0, 0.0));
    s.setValue(kGroup + QStringLiteral("echoCancellation"), o.echoCancellation);
    s.setValue(kGroup + QStringLiteral("noiseSuppression"), o.noiseSuppression);
    s.setValue(kGroup + QStringLiteral("autoGain"), o.autoGain);
}

QKeySequence pushToTalkKey() {
    return keyOr(QStringLiteral("pushToTalkKey"), QKeySequence(Qt::CTRL | Qt::Key_QuoteLeft));
}

void setPushToTalkKey(const QKeySequence& key) {
    QSettings().setValue(kGroup + QStringLiteral("pushToTalkKey"), key.toString(QKeySequence::PortableText));
}

QKeySequence muteKey() {
    return keyOr(QStringLiteral("muteKey"), QKeySequence(Qt::CTRL | Qt::Key_M));
}

void setMuteKey(const QKeySequence& key) {
    QSettings().setValue(kGroup + QStringLiteral("muteKey"), key.toString(QKeySequence::PortableText));
}

double volumeFor(quint64 userId) {
    double gain;
    bool muted;
    readPerson(userId, gain, muted);
    return gain;
}

void setVolumeFor(quint64 userId, double gain) {
    if (userId == 0) return;
    storePerson(userId, std::clamp(gain, 0.0, kMaxPeerGain), mutedForMe(userId));
}

bool mutedForMe(quint64 userId) {
    double gain;
    bool muted;
    readPerson(userId, gain, muted);
    return muted;
}

void setMutedForMe(quint64 userId, bool muted) {
    if (userId == 0) return;
    storePerson(userId, volumeFor(userId), muted);
}

int peopleSet() {
    QSettings s;
    s.beginGroup(kPeople.chopped(1));
    return int(s.childKeys().size());
}

void resetPeople() {
    QSettings().remove(kPeople.chopped(1));
}

}
