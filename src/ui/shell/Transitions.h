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

#include <QPixmap>
#include <QPointer>

class QWidget;

namespace synapsys::ui {

    /** @brief How long a cross-fade takes. */
    inline constexpr int kCrossFadeMs = 180;

    /**
     * @class CrossFade
     * @brief Fades a widget from how it looked when this was made to how it looks when this goes.
     *
     * Made just before the widget changes what it shows, it takes a picture;
     * gone just after, it lays the picture over the new content and fades it
     * away. The picture goes on top only then, after the change, because a
     * stacked widget raises the page it switches to above everything else in
     * it. Nothing happens for a widget that is not on screen, or when nothing
     * changed. The cover takes no input.
     *
     * @code
     *     {
     *         CrossFade fade(stack);
     *         stack->setCurrentWidget(next);
     *     }
     * @endcode
     */
    class CrossFade {
    public:
        /**
         * @param host The widget whose content is about to change.
         * @param ms How long the fade takes.
         */
        explicit CrossFade(QWidget* host, int ms = kCrossFadeMs);

        /** @brief Starts the fade over whatever @p host now shows. */
        ~CrossFade();

        CrossFade(const CrossFade&) = delete;
        CrossFade& operator=(const CrossFade&) = delete;

    private:
        QPointer<QWidget> host_;
        QPixmap           before_;
        int               ms_;
    };
}
