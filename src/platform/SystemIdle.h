/**
 * @file SystemIdle.h
 * @brief How long the computer has gone without keyboard or mouse input, wherever it went.
 * @author SashexSRB
 *
 * Asked of the system, so typing in another program is not mistaken for
 * being away: on Windows the last input event, on macOS the event source,
 * on Linux the desktop over D-Bus (GNOME's idle monitor, then the
 * freedesktop screensaver interface that KDE and others answer). Where none
 * of those answer, the caller falls back to input this application saw.
 */

#pragma once

#include <QtGlobal>

namespace synapsys::utils {

    /**
     * @brief Milliseconds since the last keyboard or mouse input anywhere on this computer.
     * @return The time; -1 where the system will not say.
     */
    qint64 systemIdleMs();

}
