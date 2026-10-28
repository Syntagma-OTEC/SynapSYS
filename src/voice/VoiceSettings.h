#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QKeySequence>

namespace synapsys::voice::settings {

    /** @brief Most people with a volume or Mute for me of their own; past it, new ones are not kept. */
    inline constexpr int kMaxPeopleKept = 200;

    /** @brief The loudest anyone may be made for this device: twice as they come. */
    inline constexpr double kMaxPeerGain = 2.0;

    /** @return The Voice and video settings, as kept on this device; anything out of range as the default. */
    VoiceOptions options();

    void storeOptions(const VoiceOptions& options);

    /** @return The push-to-talk key; Ctrl+` unless changed. */
    QKeySequence pushToTalkKey();
    void setPushToTalkKey(const QKeySequence& key);

    /** @return The key that mutes and unmutes; Ctrl+M unless changed. */
    QKeySequence muteKey();
    void setMuteKey(const QKeySequence& key);

    /** @return How loud @p userId is for this device: 1 unless set, 0 to kMaxPeerGain. */
    double volumeFor(quint64 userId);
    void setVolumeFor(quint64 userId, double gain);

    /** @return Whether @p userId is muted for this device. */
    bool mutedForMe(quint64 userId);
    void setMutedForMe(quint64 userId, bool muted);

    /** @return How many people have a volume or Mute for me of their own. */
    int peopleSet();

    /** @brief Back to everyone as they come. */
    void resetPeople();

}
