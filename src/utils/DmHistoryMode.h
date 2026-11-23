/**
 * @file DmHistoryMode.h
 * @brief The rules for switching a conversation's history on or off.
 * @author SashexSRB
 *
 * Either way, a switch takes both people: one asks, the other agrees. Each
 * direction of the conversation then switches at a marker in its own stream
 * of messages. The side agreeing sends its marker as it agrees, and from then
 * on what it sends follows the new mode; the side that asked, on reading
 * that marker, treats what it receives in the new mode and sends a marker
 * of its own, after which what it sends follows too.
 *
 * Because a marker travels in the same ordered stream as the messages around
 * it, both ends put every message on the same side of it, whatever crosses in
 * flight. A marker that keeps less is therefore always followed for the
 * direction it belongs to, even one that arrives after this side changed its
 * mind. One that keeps more is followed only by a side that asked for it or
 * agreed to it: the other side cannot make this one keep what it sends alone.
 *
 * None of this is what keeps a message from disk, though. Every message
 * carries its sender's keep bit, sealed with it (see DmEnvelope), and is kept
 * only if that bit and this side's keepIncoming both say so. A marker that is
 * withheld, delayed or forged therefore changes what is shown, never what is
 * kept against either side's choice.
 *
 * Pure rules, no I/O: DmMessageController sends, stores and asks as a Step
 * says, and the simulation test drives two sides against each other.
 */

#pragma once

#include "src/network/wire/DmControl.h"

#include <QString>
#include <optional>

namespace synapsys::utils::DmHistoryMode {

    using Kind = DmControl::Kind;

    /** @brief Where a conversation's history stands, on one side. */
    struct State {
        bool keepOutgoing = true; ///< What this side sends is kept.
        bool keepIncoming = true; ///< What the other side sends is kept.
        QString agreed;           ///< The mode asked for or agreed to while switching: "on", "off" or empty.
    };

    /** @brief Timeline events a switch produces. */
    enum class Event {
        None,
        SessionEphemeral, ///< The conversation started with history off.
        HistoryOff,       ///< History stops being kept from here.
        HistoryOn,        ///< History is kept from here.
        RequestedOff,     ///< Someone asked to stop keeping history.
        RequestedOn,      ///< Someone asked to keep history.
        DeclinedOff,      ///< Someone turned down stopping it.
        DeclinedOn,       ///< Someone turned down keeping it.
        Exported,         ///< Someone saved a copy of the conversation.
        PeerKeeps,        ///< The other side keeps what it sends, though this side does not keep it.
        PeerKeepsNothing, ///< The other side keeps nothing it sends, though this side would.
        Pinned,           ///< Someone pinned a message.
        Call,             ///< A call ended, was missed, declined or not answered; the line says which.
        DeviceAdded,      ///< The other person added a device (linked devices, 17d); safety words unchanged.
        DeviceRemoved,    ///< The other person removed a device.
        VerifiedByLink,   ///< This side opened the other's contact link and the keys matched (17b).
        ServerKeyChanged, ///< The linked server the other person is on took a new key; this conversation was with the old (17g-2).
        PeerForgotten,    ///< The other person's account is gone on their linked server; the conversation is closed (17g-3).
        ServerBlocked,    ///< This server's operator blocked the other person; the conversation is closed (17g-3).
        LinkKeyOld        ///< The other person was verified by a contact link for their server's old key (17g-3b).
    };

    /** @brief What to do in answer to one input. */
    struct Step {
        Kind send = Kind::None;               ///< Marker to send now, if any.
        std::optional<bool> outgoingAfter;    ///< keepOutgoing once the marker is out.
        std::optional<QString> agreedAfter;   ///< agreed once the marker is out.
        Event event = Event::None;            ///< What to show in the timeline.
        bool byMe = false;                    ///< Whether this side caused it.
        bool toDisk = false;                  ///< Whether it is written to the history file.
        bool ask = false;                     ///< Ask the user whether to agree.
        bool askKeep = false;                 ///< The mode asked about.
        bool pending = false;                 ///< A request for this is already out.
    };

    inline QString modeName(bool keep) { return keep ? QStringLiteral("on") : QStringLiteral("off"); }

    /** @brief Applies what a step says to do once its marker has been sent. */
    inline void afterSend(State& s, const Step& step) {
        if (step.outgoingAfter) s.keepOutgoing = *step.outgoingAfter;
        if (step.agreedAfter) s.agreed = *step.agreedAfter;
    }

    /** @brief This side agrees to switch: its own direction switches at the marker it sends. */
    inline Step agree(const State&, bool keep) {
        Step step;
        step.send = keep ? Kind::SetOn : Kind::SetOff;
        step.outgoingAfter = keep;
        step.agreedAfter = modeName(keep);
        step.event = keep ? Event::HistoryOn : Event::HistoryOff;
        step.byMe = true;
        // Written down either way: turning history off is what explains the gap after it.
        step.toDisk = true;
        return step;
    }

    /** @brief This side turns a request down. */
    inline Step decline(bool keep) {
        Step step;
        step.send = keep ? Kind::DeclinedOn : Kind::DeclinedOff;
        step.event = keep ? Event::DeclinedOn : Event::DeclinedOff;
        step.byMe = true;
        return step;
    }

    /** @brief This side asks to switch. */
    inline Step request(const State& s, bool keep) {
        Step step;
        if (s.keepOutgoing == keep && s.keepIncoming == keep) return step;
        if (s.agreed == modeName(keep)) { step.pending = true; return step; }

        step.send = keep ? Kind::RequestOn : Kind::RequestOff;
        step.agreedAfter = modeName(keep);
        step.event = keep ? Event::RequestedOn : Event::RequestedOff;
        step.byMe = true;
        return step;
    }

    /**
     * @brief A marker arrived from the other side.
     * @param s This side's state; what the marker itself changes is applied here.
     * @param kind The marker.
     * @return What to do about it.
     */
    inline Step received(State& s, Kind kind) {
        Step step;
        switch (kind) {
            case Kind::RequestOn:
            case Kind::RequestOff: {
                const bool keep = kind == Kind::RequestOn;
                if (s.keepOutgoing == keep && s.keepIncoming == keep) return step;

                // Both asked for the same thing: that is agreement.
                if (s.agreed == modeName(keep)) return agree(s, keep);

                step.event = keep ? Event::RequestedOn : Event::RequestedOff;
                step.ask = true;
                step.askKeep = keep;
                return step;
            }

            case Kind::SetOn:
            case Kind::SetOff: {
                const bool keep = kind == Kind::SetOn;
                // The marker says how the other side now treats what it sends.
                // Keeping less of it is always followed. Keeping more only
                // if this side asked for it or agreed to it: an unasked "on"
                // from the other side does not make this side keep anything.
                if (!keep || s.agreed == modeName(true)) s.keepIncoming = keep;

                // This side's own direction moves only for a switch it asked
                // for or agreed to.
                if (s.agreed != modeName(keep)) return step;

                if (s.keepOutgoing != keep) {
                    // Their marker answers our request: now ours, and the switch is done.
                    step.send = kind;
                    step.outgoingAfter = keep;
                    step.agreedAfter = QString();
                    step.event = keep ? Event::HistoryOn : Event::HistoryOff;
                    step.toDisk = true;
                } else {
                    s.agreed.clear();
                }
                return step;
            }

            case Kind::DeclinedOn:
            case Kind::DeclinedOff: {
                const bool keep = kind == Kind::DeclinedOn;
                if (s.agreed != modeName(keep) || s.keepOutgoing == keep) return step;
                s.agreed.clear();
                step.event = keep ? Event::DeclinedOn : Event::DeclinedOff;
                return step;
            }

            case Kind::Exported:
                step.event = Event::Exported;
                step.toDisk = s.keepOutgoing && s.keepIncoming;
                return step;

            case Kind::End:
            case Kind::Delete:
            case Kind::Edit:
            case Kind::Pin:
            case Kind::Unpin:
            case Kind::React:
            case Kind::Unreact:
            case Kind::Call:
            case Kind::VerifyCall:
            case Kind::LogHead:
            case Kind::PeerHead:
            case Kind::Friend:
            case Kind::Presence:
            case Kind::RequestAnswered:
            case Kind::PeerName:
            case Kind::PeerPending:
            case Kind::RequestCanceled:
            case Kind::DeviceName:
            case Kind::AccountKeys:
            case Kind::AccountKeysAck:
            case Kind::SyncHead:
            case Kind::KeysNeed:
            case Kind::KeysNone:
            case Kind::None:
                return step;
        }
        return step;
    }

}
