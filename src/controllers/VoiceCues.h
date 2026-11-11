/**
 * @file VoiceCues.h
 * @brief The short sounds of calls: joining and leaving, mute and deafen, and streams.
 * @author SashexSRB
 */

#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSet>

namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { enum class Cue; }

namespace synapsys::controller {

    class VoiceController;

    /**
     * @class VoiceCues
     * @brief Watches the call this device is in and plays a cue for what changed in it.
     *
     * Each change of the voice controller's state is compared with the last
     * one seen: this device joining, leaving, moving or coming back after a
     * drop; its mute and deafen, its own or a moderator's; going live; and
     * the people of its room coming, going and going live. DM calls list no
     * members, so DmCallController says when the other side answers or ends.
     * Nothing plays while the app is locked, in Do Not Disturb, or while
     * deafened (but the deafen cues themselves); another person's cue plays
     * at most once a second.
     */
    class VoiceCues : public QObject {
        Q_OBJECT

    public:
        /** @brief The least time between two cues of other people, so a busy room is not a drum roll. */
        static constexpr int kOtherGapMs = 1000;

        VoiceCues(VoiceController* voice, session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Follows the voice controller. Call once. */
        void connectSignals();

        /** @brief The other side of this device's DM call answered it. */
        void peerAnswered();

        /** @brief The other side of this device's DM call declined or ended it; this device leaves next. */
        void peerEnded();

    private:
        /** @brief What a cue is compared against. */
        struct State {
            bool in = false;              ///< In a call, connected.
            bool out = true;              ///< In none and joining none.
            quint64 channel = 0;
            quint64 dmPeer = 0;
            bool reconnecting = false;
            bool listed = false;          ///< This device is in its channel's member list yet.
            quint64 room = 0;
            bool muted = false;           ///< By itself or a moderator.
            bool deafened = false;        ///< Likewise.
            bool heard = false;           ///< Not muted, and on stage in a stage room.
            bool live = false;
            QSet<quint64> mates;          ///< The others in this device's room.
            QSet<quint64> liveMates;      ///< Those of them who are live.
        };

        State snapshot() const;
        void update();

        /** @brief Plays @p cue if nothing holds it back; @p other: about someone else, so at most once a second. */
        void play(ui::Cue cue, bool other);

        VoiceController* voice_ = nullptr;
        session::ClientSession* session_ = nullptr;

        State last_;
        QElapsedTimer lastOther_;

        /** @brief Whether this device has been in a call since it was last out of every call. */
        bool inCall_ = false;

        /** @brief Started when the other side ended a DM call: this device's own leave then plays nothing. */
        QElapsedTimer peerEnded_;
    };
}
