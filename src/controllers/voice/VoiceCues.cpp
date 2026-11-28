/**
 * @file VoiceCues.cpp
 * @brief Implementation of VoiceCues.h.
 * @author SashexSRB
 */

#include "VoiceCues.h"
#include "src/controllers/session/AppLockController.h"
#include "VoiceController.h"
#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/CallSource.h"
#include "src/session/ClientSession.h"
#include "src/ui/notify/SoundBank.h"
#include "src/prefs/SoundPrefs.h"

namespace synapsys::controller {

using ui::Cue;
using utils::SoundPrefs::VoiceGroup;

namespace {

    /** @brief How long after the other side ends a DM call this device's own leave stays quiet. */
    constexpr int kPeerEndedQuietMs = 3000;

    VoiceGroup groupOf(Cue cue) {
        switch (cue) {
            case Cue::MuteSelf: case Cue::UnmuteSelf: case Cue::DeafenOther: case Cue::UndeafenOther:
                return VoiceGroup::MuteDeafen;
            case Cue::StreamStart: case Cue::StreamOtherJoins: case Cue::StreamEnd:
                return VoiceGroup::Streams;
            default:
                return VoiceGroup::JoinLeave;
        }
    }
}

VoiceCues::VoiceCues(VoiceController* voice, ChannelSources* sources, session::ClientSession* session, QObject* parent)
    : QObject(parent), voice_(voice), sources_(sources), session_(session) {}

void VoiceCues::connectSignals() {
    connect(voice_, &VoiceController::stateChanged, this, &VoiceCues::update);
    connect(voice_, &VoiceController::liveChanged, this, &VoiceCues::update);
    connect(voice_, &VoiceController::roomsChanged, this, &VoiceCues::update);
    connect(voice_, &VoiceController::callsChanged, this, [this](quint64 channelId) {
        if (channelId == 0 || channelId == voice_->channel()) update();
    });
    connect(sources_, &ChannelSources::callsChanged, this, &VoiceCues::update);
    last_ = snapshot();
    inCall_ = last_.in;
}

void VoiceCues::peerAnswered() {
    play(Cue::CallJoinOther, true);
}

void VoiceCues::peerEnded() {
    play(Cue::CallLeaveOther, true);
    peerEnded_.start();
}

VoiceCues::State VoiceCues::snapshot() const {
    State s;
    s.in = voice_->phase() == VoiceController::Phase::In;
    s.out = voice_->phase() == VoiceController::Phase::Out;
    s.place = sources_->myCall();
    s.dmPeer = voice_->dmPeer();
    s.reconnecting = voice_->reconnecting();
    s.muted = voice_->muted();
    s.deafened = voice_->deafened();
    s.live = voice_->showing(voice::VideoKind::Screen) || voice_->showing(voice::VideoKind::Camera);
    s.heard = !s.muted;
    CallSource* calls = s.in ? sources_->calls(s.place) : nullptr;
    if (!calls) return s;

    // A channel's call, here or in a hub, lists who is in which room, and what a moderator did to whom.
    const quint64 me = calls->me(s.place);
    const QVector<CallMember> members = calls->members(s.place);
    const VoiceChannelSetup setup = calls->setup(s.place);
    for (const CallMember& m : members) {
        if (m.userId != me) continue;
        s.listed = true;
        s.room = m.roomId;
        s.muted = s.muted || m.serverMuted;
        s.deafened = s.deafened || m.serverDeafened;
        const VoiceRoomInfo* room = setup.room(m.roomId);
        s.heard = !s.muted && (!room || !room->stage || m.onStage);
    }
    if (!s.listed) return s;

    for (const CallMember& m : members) {
        if (m.userId == me || m.roomId != s.room) continue;
        s.mates.insert(m.userId);
        if (m.live()) s.liveMates.insert(m.userId);
    }
    return s;
}

void VoiceCues::update() {
    const State was = last_;
    const State now = snapshot();
    last_ = now;

    // Out: only once out of every call, and only after being in one; going from one call to the next says only the joining.
    if (!now.in) {
        if (now.out && inCall_) {
            inCall_ = false;
            if (!(peerEnded_.isValid() && peerEnded_.elapsed() < kPeerEndedQuietMs)) play(Cue::CallLeaveSelf, false);
        }
        return;
    }
    inCall_ = true;

    // In: newly, in another call, back after a drop, or moved to another room. Who was already there says nothing.
    const bool moved = was.listed && now.listed && now.room != was.room;
    if (!was.in || now.place != was.place || now.dmPeer != was.dmPeer
        || (was.reconnecting && !now.reconnecting) || moved) {
        play(Cue::CallJoinSelf, false);
        return;
    }

    // A deafen mutes too: then the deafen alone is said. The first listing adds what a moderator did and the stage,
    // which this device did not just change: only the same kind of state is compared.
    if (now.listed == was.listed) {
        if (now.deafened != was.deafened) play(now.deafened ? Cue::DeafenOther : Cue::UndeafenOther, false);
        else if (now.heard != was.heard) play(now.heard ? Cue::UnmuteSelf : Cue::MuteSelf, false);
    }

    if (now.live != was.live) play(now.live ? Cue::StreamStart : Cue::StreamEnd, false);

    // The others: the first listing only sets the baseline.
    if (!was.listed || !now.listed) return;
    const QSet<quint64> joined = now.mates - was.mates;
    const QSet<quint64> left = was.mates - now.mates;
    const QSet<quint64> wentLive = now.liveMates - was.liveMates;
    const QSet<quint64> stopped = (was.liveMates - now.liveMates) & now.mates;

    // Someone coming while this device is live comes to watch it.
    if (!joined.isEmpty()) play(now.live ? Cue::StreamOtherJoins : Cue::CallJoinOther, true);
    else if (!left.isEmpty()) play(Cue::CallLeaveOther, true);
    else if (!wentLive.isEmpty()) play(Cue::StreamOtherJoins, true);
    else if (!stopped.isEmpty()) play(Cue::StreamEnd, true);
}

void VoiceCues::play(Cue cue, bool other) {
    if (!utils::SoundPrefs::enabled(groupOf(cue))) return;
    if (AppLockController::isLocked()) return;
    if (session_->presenceChoice() == model::Presence::DoNotDisturb) return;

    // Deafened hears nothing, the cues that say so aside.
    const bool deafenCue = cue == Cue::DeafenOther || cue == Cue::UndeafenOther;
    if (last_.deafened && !deafenCue) return;

    if (other) {
        if (lastOther_.isValid() && lastOther_.elapsed() < kOtherGapMs) return;
        lastOther_.start();
    }
    ui::SoundBank::shared().play(cue, true);
}
}
