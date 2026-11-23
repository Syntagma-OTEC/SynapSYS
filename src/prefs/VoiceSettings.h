#pragma once

#include "src/voice/engine/VoiceEngine.h"

#include <QKeySequence>
#include <QVector>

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

    /** @return The key held to be heard over the rest of one's room; P unless changed. */
    QKeySequence priorityKey();
    void setPriorityKey(const QKeySequence& key);

    /** @return The key held to talk to every room at once; B unless changed. */
    QKeySequence broadcastKey();
    void setBroadcastKey(const QKeySequence& key);

    /** @brief Most whisper keys. */
    inline constexpr int kMaxWhisperKeys = 5;

    /** @brief Most channels a whisper key remembers a target for. */
    inline constexpr int kMaxWhisperChannels = 100;

    /**
     * @brief A key held to whisper: to a person or to a room, picked in each channel.
     *
     * A person key whispers to whoever was last picked from a person's menu
     * (Whisper to …); a room key to the room picked from that room's menu.
     */
    struct WhisperKey {
        int id = 0;           ///< Stays with the key while others come and go; its targets are kept under it.
        QKeySequence key;
        bool room = false;    ///< Else a person.
    };

    /** @return The whisper keys; one person key on F until changed. A key just added may have no key yet. */
    QVector<WhisperKey> whisperKeys();

    /** @brief Keeps @p keys, at most kMaxWhisperKeys; the targets of keys no longer there go. */
    void setWhisperKeys(const QVector<WhisperKey>& keys);

    /** @return Whom or which room whisper key @p keyId reaches in @p channelId; 0 when none was picked. */
    quint64 whisperTarget(int keyId, quint64 channelId);
    void setWhisperTarget(int keyId, quint64 channelId, quint64 target);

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

    /** @return How loud @p userId's stream sound is for this device: 1 unless set, 0 to kMaxPeerGain. */
    double streamVolumeFor(quint64 userId);
    void setStreamVolumeFor(quint64 userId, double gain);

    /** @return Whether @p userId's stream sound is muted for this device. */
    bool streamMutedFor(quint64 userId);
    void setStreamMutedFor(quint64 userId, bool muted);

    /** @brief Which of someone's pictures to show while they share a screen and their camera. */
    enum class StreamShow : quint8 { Both = 0, Screen = 1, Camera = 2 };

    /** @return What this device shows of @p userId's stream: both unless picked otherwise. */
    StreamShow streamShowFor(quint64 userId);

    /** @brief Keeps the pick for @p userId; at most kMaxPeopleKept people have one. */
    void setStreamShowFor(quint64 userId, StreamShow show);

}
