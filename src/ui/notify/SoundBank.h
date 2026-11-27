/**
 * @file SoundBank.h
 * @brief The app's short sounds (by Cytoxic, CC BY-NC-SA 4.0), loaded once and ready to play at once.
 * @author SashexSRB
 */

#pragma once

#include <QObject>
#include <QUrl>

#include <array>

class QAudioDevice;
class QSoundEffect;

namespace synapsys::ui {

    /** @brief One sound of assets/sounds, named for what it is first meant for. */
    enum class Cue {
        NotificationBeep, IncomingCall,
        CallJoinSelf, CallJoinOther, CallLeaveSelf, CallLeaveOther,
        MuteSelf, UnmuteSelf, DeafenOther, UndeafenOther,
        StreamStart, StreamOtherJoins, StreamEnd
    };

    /** @brief Plays a Cue once, at the Sounds volume; one for the whole app. */
    class SoundBank : public QObject {
        Q_OBJECT

    public:
        static constexpr int kCues = int(Cue::StreamEnd) + 1;

        /** @return The app's one; made on first use, gone with the application. */
        static SoundBank& shared();

        /** @brief Plays @p cue from the start. */
        void play(Cue cue, bool callSpeakers);

        /** @return Where @p cue's sound is, in the resources. */
        static QUrl source(Cue cue);

        /** @return The speakers chosen in Voice and video, or the system's when none is or it is gone. */
        static QAudioDevice callSpeakers();

        /** @brief Plays @p effect from the start now, or as soon as it has loaded its file. */
        static void start(QSoundEffect* effect);

        /** @brief Stops @p effect, and a start() still waiting for its file. */
        static void stop(QSoundEffect* effect);

    private:
        explicit SoundBank(QObject* parent);

        std::array<QSoundEffect*, kCues> effects_{};
    };
}
