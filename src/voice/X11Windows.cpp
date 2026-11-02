#include "X11Windows.h"

#if defined(SYNAPSYS_HAVE_XCB)

#include <QGuiApplication>
#include <QtGui/qguiapplication_platform.h>

#include <xcb/xcb.h>

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace {
    /** @brief The longest property read, in 32-bit units: a title of 2 KiB. */
    constexpr uint32_t kMaxPropertyWords = 512;

    struct FreeReply {
        void operator()(void* p) const { std::free(p); }
    };
    template <class T> using Reply = std::unique_ptr<T, FreeReply>;

    xcb_atom_t atom(xcb_connection_t* c, const char* name) {
        const Reply<xcb_intern_atom_reply_t> r(xcb_intern_atom_reply(c, xcb_intern_atom(c, 1, uint16_t(std::strlen(name)), name), nullptr));
        return r ? r->atom : xcb_atom_t(XCB_ATOM_NONE);
    }

    /** @return A window's property, at most kMaxPropertyWords long; null when it has none. */
    Reply<xcb_get_property_reply_t> property(xcb_connection_t* c, xcb_window_t w, xcb_atom_t prop, xcb_atom_t type) {
        if (prop == XCB_ATOM_NONE) return nullptr;
        Reply<xcb_get_property_reply_t> r(xcb_get_property_reply(c, xcb_get_property(c, 0, w, prop, type, 0, kMaxPropertyWords), nullptr));
        if (!r || r->type == XCB_ATOM_NONE || xcb_get_property_value_length(r.get()) <= 0) return nullptr;
        return r;
    }

    QString text(const xcb_get_property_reply_t* r, bool utf8) {
        const auto* bytes = static_cast<const char*>(xcb_get_property_value(r));
        const int length = xcb_get_property_value_length(r);
        return utf8 ? QString::fromUtf8(bytes, length) : QString::fromLatin1(bytes, length);
    }
}

namespace synapsys::voice::x11 {

bool available() {
    const auto* x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    return x11 && x11->connection();
}

QList<Window> shareableWindows() {
    QList<Window> out;
    const auto* x11 = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
    xcb_connection_t* c = x11 ? x11->connection() : nullptr;
    if (!c) return out;

    const xcb_screen_t* screen = xcb_setup_roots_iterator(xcb_get_setup(c)).data;
    if (!screen) return out;

    const xcb_atom_t clientList = atom(c, "_NET_CLIENT_LIST");
    const xcb_atom_t netName = atom(c, "_NET_WM_NAME");
    const xcb_atom_t utf8 = atom(c, "UTF8_STRING");
    const xcb_atom_t type = atom(c, "_NET_WM_WINDOW_TYPE");
    const xcb_atom_t pidAtom = atom(c, "_NET_WM_PID");
    const xcb_atom_t notShared[] = { atom(c, "_NET_WM_WINDOW_TYPE_DOCK"), atom(c, "_NET_WM_WINDOW_TYPE_DESKTOP"),
                                     atom(c, "_NET_WM_WINDOW_TYPE_SPLASH"), atom(c, "_NET_WM_WINDOW_TYPE_TOOLBAR"),
                                     atom(c, "_NET_WM_WINDOW_TYPE_MENU") };

    const auto list = property(c, screen->root, clientList, XCB_ATOM_WINDOW);
    if (!list) return out;
    const auto* windows = static_cast<const xcb_window_t*>(xcb_get_property_value(list.get()));
    const int count = xcb_get_property_value_length(list.get()) / int(sizeof(xcb_window_t));
    const auto own = uint32_t(getpid());

    for (int i = 0; i < count && out.size() < kMaxWindows; ++i) {
        const xcb_window_t w = windows[i];

        // Panels, docks and the desktop are not windows one shares; nor are this app's own.
        bool skip = false;
        if (const auto t = property(c, w, type, XCB_ATOM_ATOM)) {
            const auto* types = static_cast<const xcb_atom_t*>(xcb_get_property_value(t.get()));
            const int n = xcb_get_property_value_length(t.get()) / int(sizeof(xcb_atom_t));
            for (int k = 0; k < n && !skip; ++k)
                for (xcb_atom_t no : notShared)
                    if (no != XCB_ATOM_NONE && types[k] == no) skip = true;
        }
        quint32 pid = 0;
        if (const auto p = property(c, w, pidAtom, XCB_ATOM_CARDINAL); p && xcb_get_property_value_length(p.get()) >= 4)
            pid = *static_cast<const uint32_t*>(xcb_get_property_value(p.get()));
        if (pid != 0 && pid == own) skip = true;
        if (skip) continue;

        // The UTF-8 title first, the old one only without it.
        Window win;
        win.id = w;
        win.pid = pid;
        if (const auto n = property(c, w, netName, utf8)) win.title = text(n.get(), true);
        else if (const auto old = property(c, w, XCB_ATOM_WM_NAME, XCB_ATOM_STRING)) win.title = text(old.get(), false);
        win.title = win.title.simplified().left(200);
        if (win.title.isEmpty()) continue;

        // WM_CLASS is "instance\0Class\0": the class names the program.
        if (const auto cls = property(c, w, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING)) {
            const QList<QByteArray> parts = QByteArray(static_cast<const char*>(xcb_get_property_value(cls.get())),
                                                       xcb_get_property_value_length(cls.get())).split('\0');
            win.app = QString::fromLatin1(parts.value(1).isEmpty() ? parts.value(0) : parts.value(1)).simplified().left(60);
        }
        const Reply<xcb_get_window_attributes_reply_t> attrs(xcb_get_window_attributes_reply(c, xcb_get_window_attributes(c, w), nullptr));
        win.shown = attrs && attrs->map_state == XCB_MAP_STATE_VIEWABLE;
        out.append(win);
    }

    // What can be shared now first; the rest after, as the window manager has them.
    std::stable_partition(out.begin(), out.end(), [](const Window& w) { return w.shown; });
    return out;
}

}

#else

namespace synapsys::voice::x11 {

bool available() { return false; }
QList<Window> shareableWindows() { return {}; }

}

#endif
