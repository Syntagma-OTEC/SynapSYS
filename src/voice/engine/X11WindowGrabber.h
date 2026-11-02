#pragma once

#include <QImage>
#include <QSize>
#include <QString>

#include <memory>

namespace synapsys::voice {

    /**
     * @class X11WindowGrabber
     * @brief One X11 window's own picture, also while other windows cover it.
     *
     * Without a compositor, X11 keeps no picture of a window apart from the
     * screen: reading a window then yields whatever lies on top of it there
     * (Qt's window capture and QScreen::grabWindow() both do). This class asks
     * the server to keep the window's content offscreen (Composite, automatic
     * redirection, which changes nothing on screen) and reads that, through
     * shared memory where the server offers it.
     *
     * A window on another workspace is not drawn at all, so there is nothing
     * to read until it is shown again: grab() then returns a null image.
     *
     * Each grabber has its own connection to the X server and is used from one
     * thread at a time. Without XCB at build time, open() always fails.
     */
    class X11WindowGrabber {
    public:
        explicit X11WindowGrabber(quint64 window);
        ~X11WindowGrabber();

        X11WindowGrabber(const X11WindowGrabber&) = delete;
        X11WindowGrabber& operator=(const X11WindowGrabber&) = delete;

        /** @return Whether this build can read windows this way at all. */
        static bool supported();

        /** @brief Connects and starts keeping the window's picture; @p why says what failed. */
        bool open(QString* why = nullptr);

        /**
         * @return The window's content now, 32-bit RGB; valid until the next grab(). Null when the
         *         window is gone or not shown (another workspace, minimized).
         */
        QImage grab();

        /** @return Whether the window no longer exists (closed), as opposed to not shown for now. */
        bool gone() const { return gone_; }

        /** @return A small picture of @p window as it is now, at most @p box; null when there is none. */
        static QImage snapshot(quint64 window, const QSize& box);

    private:
        struct State;
        std::unique_ptr<State> d_;
        quint64 window_ = 0;
        bool gone_ = false;
    };

}
