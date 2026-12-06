/**
 * @file ShownPresence.h
 * @brief How a person's presence is shown: the mark in the corner of their picture and the words under their name.
 * @author SashexSRB
 */

#pragma once

#include "src/model/Presence.h"

#include <cstdint>

namespace synapsys::model {

    /** @brief A presence as a view shows it; the first four equal Presence, so a chosen one casts. */
    enum class Shown : std::uint8_t {
        Online       = 0, ///< A green dot.
        Idle         = 1, ///< An amber crescent.
        DoNotDisturb = 2, ///< A red dot with a bar across it.
        Invisible    = 3, ///< A grey ring: one's own choice, and what a view shows for not connected here.
        Offline,          ///< Not connected; no mark, the row's fade says it.
        Banned,           ///< Banned or deactivated: a dark red dot.
        Unknown,          ///< A linked friend who does not share it; no mark.
    };

    /** @return How a chosen presence is shown. */
    inline Shown shownOf(Presence p) { return static_cast<Shown>(p); }

    /** @return Whether @p s is someone there: Online, Idle or Do Not Disturb. */
    inline bool isPresent(Shown s) { return s == Shown::Online || s == Shown::Idle || s == Shown::DoNotDisturb; }
}
