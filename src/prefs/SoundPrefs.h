/**
 * @file SoundPrefs.h
 * @brief Which notification sounds play, and how loud, kept per device.
 * @author SashexSRB
 */

#pragma once

#include <QSettings>

#include <algorithm>

namespace synapsys::utils::SoundPrefs {

    /** @brief What a sound is for. */
    enum class Kind { Mention, DirectMessage, Reminder, Assigned, AllMessages };

    inline QString keyOf(Kind kind) {
        switch (kind) {
            case Kind::Mention:       return QStringLiteral("sounds/mentions");
            case Kind::DirectMessage: return QStringLiteral("sounds/directMessages");
            case Kind::Reminder:      return QStringLiteral("sounds/reminders");
            case Kind::Assigned:      return QStringLiteral("sounds/assigned");
            default:                  return QStringLiteral("sounds/allMessages");
        }
    }

    /** @return Whether a kind of sound plays: mentions, DMs and reminders unless turned off; the rest only once turned on. */
    inline bool enabled(Kind kind) {
        const bool byDefault = kind == Kind::Mention || kind == Kind::DirectMessage || kind == Kind::Reminder;
        return QSettings().value(keyOf(kind), byDefault).toBool();
    }

    inline void setEnabled(Kind kind, bool on) { QSettings().setValue(keyOf(kind), on); }

    /** @brief The call and voice sounds, turned on or off a group at a time. */
    enum class VoiceGroup { JoinLeave, MuteDeafen, Streams, Ring };

    inline QString keyOf(VoiceGroup group) {
        switch (group) {
            case VoiceGroup::JoinLeave:  return QStringLiteral("sounds/voiceJoinLeave");
            case VoiceGroup::MuteDeafen: return QStringLiteral("sounds/voiceMuteDeafen");
            case VoiceGroup::Streams:    return QStringLiteral("sounds/voiceStreams");
            default:                     return QStringLiteral("sounds/callRing");
        }
    }

    /** @return Whether a group of call sounds plays: every one does until turned off. */
    inline bool enabled(VoiceGroup group) { return QSettings().value(keyOf(group), true).toBool(); }

    inline void setEnabled(VoiceGroup group, bool on) { QSettings().setValue(keyOf(group), on); }

    /** @return The volume, 0 to 100. */
    inline int volume() { return std::clamp(QSettings().value("sounds/volume", 60).toInt(), 0, 100); }

    inline void setVolume(int percent) { QSettings().setValue("sounds/volume", std::clamp(percent, 0, 100)); }
}
