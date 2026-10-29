#pragma once

#include <QList>
#include <QString>

namespace synapsys::voice::x11 {

    /** @brief A window someone might share, as the window manager lists it. */
    struct Window {
        quint64 id = 0;
        QString title;  ///< Its own title, as the window gives it; untrusted text.
        QString app;    ///< The program it belongs to (its class); may be empty.
        bool shown = true;  ///< Drawn now; false on another workspace or minimized, where nothing can be read.
        qint64 pid = 0;     ///< Its program's process, as the window says (_NET_WM_PID); 0 when it does not.
    };

    /** @brief The most windows listed; a desktop with more is not usual. */
    constexpr int kMaxWindows = 200;

    /** @return Whether this session runs on X11, where the list below is read. */
    bool available();

    /**
     * @return The windows the window manager lists, in its order: not panels, docks or the
     *         desktop, not this app's own, not untitled ones; those shown first. Empty when not on X11.
     *
     * Qt's own list on X11 shows panels and desktops and, for many windows,
     * no title at all ("Window 0x…"), as it reads only the old Latin-1 name;
     * this one reads _NET_WM_NAME first.
     */
    QList<Window> shareableWindows();

}
