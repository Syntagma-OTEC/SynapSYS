/**
 * @file Transitions.h
 * @brief Softens the window changing what it shows.
 * @author SashexSRB
 *
 * A switch from one page to another, or from the login to the chat, is a
 * single frame otherwise: here the old picture is laid over the new one
 * and faded away, so the change reads as one rather than as a jump.
 */

#pragma once

class QWidget;

namespace synapsys::ui {

    /** @brief How long a cross-fade takes. */
    inline constexpr int kCrossFadeMs = 180;

    /**
     * @brief Covers @p host with a picture of how it looks now, and fades the picture away.
     *
     * Call it just before changing what @p host shows. Nothing happens for
     * a host that is not on screen. The cover takes no input.
     *
     * @param host The widget whose content is about to change.
     * @param ms How long the fade takes.
     */
    void crossFade(QWidget* host, int ms = kCrossFadeMs);
}
