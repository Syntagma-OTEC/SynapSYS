#include "VoiceSettings.h"

#include <QSettings>

#include <algorithm>

namespace synapsys::voice::settings {

namespace {
    const QString kGroup = QStringLiteral("voice/");
    const QString kPeople = QStringLiteral("voice/people/");
    const QString kWhisper = QStringLiteral("voice/whisper");
    const QString kTargets = QStringLiteral("voice/whisperTargets/");
    const QString kStreamShow = QStringLiteral("voice/streamShow/");
    const QString kStreamSound = QStringLiteral("voice/streamSound/");

    /** @brief One person's stream sound, as "gain,muted"; as they come unless set. */
    void readStreamSound(quint64 userId, double& gain, bool& muted) {
        gain = 1.0;
        muted = false;
        const QStringList parts = QSettings().value(kStreamSound + QString::number(userId)).toString().split(QLatin1Char(','));
        if (parts.size() != 2) return;
        bool ok = false;
        const double g = parts[0].toDouble(&ok);
        if (ok && g >= 0.0 && g <= kMaxPeerGain) gain = g;
        muted = parts[1] == QLatin1String("1");
    }

    void storeStreamSound(quint64 userId, double gain, bool muted) {
        QSettings s;
        const QString key = kStreamSound + QString::number(userId);
        if (gain == 1.0 && !muted) {
            s.remove(key);
            return;
        }
        s.beginGroup(kStreamSound.chopped(1));
        const bool full = !s.contains(QString::number(userId)) && s.childKeys().size() >= kMaxPeopleKept;
        s.endGroup();
        if (!full) s.setValue(key, QStringLiteral("%1,%2").arg(gain, 0, 'f', 2).arg(muted ? 1 : 0));
    }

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
    o.hardwareVideo = s.value(kGroup + QStringLiteral("hardwareVideo"), true).toBool();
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
    s.setValue(kGroup + QStringLiteral("hardwareVideo"), o.hardwareVideo);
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

QKeySequence priorityKey() {
    return keyOr(QStringLiteral("priorityKey"), QKeySequence(Qt::Key_P));
}

void setPriorityKey(const QKeySequence& key) {
    QSettings().setValue(kGroup + QStringLiteral("priorityKey"), key.toString(QKeySequence::PortableText));
}

QKeySequence broadcastKey() {
    return keyOr(QStringLiteral("broadcastKey"), QKeySequence(Qt::Key_B));
}

void setBroadcastKey(const QKeySequence& key) {
    QSettings().setValue(kGroup + QStringLiteral("broadcastKey"), key.toString(QKeySequence::PortableText));
}

QVector<WhisperKey> whisperKeys() {
    QSettings s;
    if (!s.contains(kWhisper + QStringLiteral("/size"))) return { WhisperKey{ 1, QKeySequence(Qt::Key_F), false } };

    QVector<WhisperKey> out;
    const int n = std::min(s.beginReadArray(kWhisper), kMaxWhisperKeys);
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        WhisperKey k;
        k.id = s.value(QStringLiteral("id")).toInt();
        const QString stored = s.value(QStringLiteral("key")).toString();
        k.key = stored.size() <= 64 ? QKeySequence::fromString(stored, QKeySequence::PortableText) : QKeySequence();
        k.room = s.value(QStringLiteral("room")).toBool();
        if (k.id > 0 && k.key.count() <= 1) out.append(k);  // Without a key yet while it is being set.
    }
    s.endArray();
    return out;
}

void setWhisperKeys(const QVector<WhisperKey>& keys) {
    QSettings s;
    const QVector<WhisperKey> before = whisperKeys();

    s.beginWriteArray(kWhisper, std::min<int>(int(keys.size()), kMaxWhisperKeys));
    for (int i = 0; i < keys.size() && i < kMaxWhisperKeys; ++i) {
        s.setArrayIndex(i);
        s.setValue(QStringLiteral("id"), keys[i].id);
        s.setValue(QStringLiteral("key"), keys[i].key.toString(QKeySequence::PortableText));
        s.setValue(QStringLiteral("room"), keys[i].room);
    }
    s.endArray();

    // A key gone, or turned from person to room or back, forgets what it reached.
    for (const WhisperKey& old : before) {
        const auto now = std::find_if(keys.cbegin(), keys.cend(), [&old](const WhisperKey& k) { return k.id == old.id; });
        if (now == keys.cend() || now->room != old.room) s.remove(kTargets + QString::number(old.id));
    }
}

quint64 whisperTarget(int keyId, quint64 channelId) {
    bool ok = false;
    const quint64 id = QSettings().value(kTargets + QString::number(keyId) + QLatin1Char('/') + QString::number(channelId)).toString().toULongLong(&ok);
    return ok ? id : 0;
}

void setWhisperTarget(int keyId, quint64 channelId, quint64 target) {
    if (keyId <= 0 || channelId == 0) return;

    QSettings s;
    const QString name = kTargets + QString::number(keyId) + QLatin1Char('/') + QString::number(channelId);
    s.beginGroup(kTargets + QString::number(keyId));
    const bool full = !s.contains(QString::number(channelId)) && s.childKeys().size() >= kMaxWhisperChannels;
    s.endGroup();
    if (full) return;

    // The id goes in as text: a QSettings number may not hold all 64 bits.
    s.setValue(name, QString::number(target));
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
    QSettings().remove(kStreamShow.chopped(1));
    QSettings().remove(kStreamSound.chopped(1));
}

double streamVolumeFor(quint64 userId) {
    double gain;
    bool muted;
    readStreamSound(userId, gain, muted);
    return gain;
}

void setStreamVolumeFor(quint64 userId, double gain) {
    if (userId == 0) return;
    storeStreamSound(userId, std::clamp(gain, 0.0, kMaxPeerGain), streamMutedFor(userId));
}

bool streamMutedFor(quint64 userId) {
    double gain;
    bool muted;
    readStreamSound(userId, gain, muted);
    return muted;
}

void setStreamMutedFor(quint64 userId, bool muted) {
    if (userId == 0) return;
    storeStreamSound(userId, streamVolumeFor(userId), muted);
}

StreamShow streamShowFor(quint64 userId) {
    const int v = QSettings().value(kStreamShow + QString::number(userId), 0).toInt();
    return v == 1 ? StreamShow::Screen : v == 2 ? StreamShow::Camera : StreamShow::Both;
}

void setStreamShowFor(quint64 userId, StreamShow show) {
    QSettings s;
    const QString key = kStreamShow + QString::number(userId);
    if (show == StreamShow::Both) {
        s.remove(key);
        return;
    }

    // A new person past the cap is not kept, as with volumes.
    s.beginGroup(kStreamShow.chopped(1));
    const bool full = !s.contains(QString::number(userId)) && s.childKeys().size() >= kMaxPeopleKept;
    s.endGroup();
    if (!full) s.setValue(key, int(show));
}

}
