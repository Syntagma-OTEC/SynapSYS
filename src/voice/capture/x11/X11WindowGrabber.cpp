#include "X11WindowGrabber.h"

#if defined(SYNAPSYS_HAVE_XCB)

#include <xcb/composite.h>
#include <xcb/shm.h>
#include <xcb/xcb.h>

#include <sys/ipc.h>
#include <sys/shm.h>

#include <cstdlib>

namespace synapsys::voice {

namespace {
    /** @brief The largest window read, in pixels a side; anything larger is not a real window. */
    constexpr int kMaxSide = 8192;

    struct FreeReply {
        void operator()(void* p) const { std::free(p); }
    };
    template <class T> using Reply = std::unique_ptr<T, FreeReply>;
}

struct X11WindowGrabber::State {
    xcb_connection_t* c = nullptr;
    bool redirected = false;

    // Shared memory with the server, grown as windows grow; none when the server has no MIT-SHM.
    bool shm = false;
    xcb_shm_seg_t seg = 0;
    int shmId = -1;
    uchar* shmData = nullptr;
    std::size_t shmSize = 0;

    QByteArray copy;  ///< Without shared memory: the last picture, read through the socket.

    ~State() {
        if (shmData) shmdt(shmData);
        if (c) xcb_disconnect(c);
    }

    void dropShm() {
        if (seg) xcb_shm_detach(c, seg);
        if (shmData) shmdt(shmData);
        seg = 0;
        shmData = nullptr;
        shmSize = 0;
    }

    /** @brief Makes the shared memory hold at least @p size bytes. */
    bool ensureShm(std::size_t size) {
        if (shmData && shmSize >= size) return true;
        dropShm();
        shmId = shmget(IPC_PRIVATE, size, IPC_CREAT | 0600);
        if (shmId < 0) return false;
        shmData = static_cast<uchar*>(shmat(shmId, nullptr, 0));
        if (shmData == reinterpret_cast<uchar*>(-1)) {
            shmData = nullptr;
            shmctl(shmId, IPC_RMID, nullptr);
            return false;
        }
        seg = xcb_generate_id(c);
        const Reply<xcb_generic_error_t> err(xcb_request_check(c, xcb_shm_attach_checked(c, seg, uint32_t(shmId), 0)));
        // Gone with the last user: no segment is left behind if this process dies.
        shmctl(shmId, IPC_RMID, nullptr);
        if (err) {
            seg = 0;
            shmdt(shmData);
            shmData = nullptr;
            return false;
        }
        shmSize = size;
        return true;
    }
};

X11WindowGrabber::X11WindowGrabber(quint64 window) : window_(window) {}

X11WindowGrabber::~X11WindowGrabber() {
    if (d_ && d_->c && d_->redirected) {
        xcb_composite_unredirect_window(d_->c, xcb_window_t(window_), XCB_COMPOSITE_REDIRECT_AUTOMATIC);
        d_->dropShm();
        xcb_flush(d_->c);
    }
}

bool X11WindowGrabber::supported() {
    return true;
}

bool X11WindowGrabber::open(QString* why) {
    auto fail = [why](const char* what) {
        if (why) *why = QString::fromLatin1(what);
        return false;
    };

    d_ = std::make_unique<State>();
    d_->c = xcb_connect(nullptr, nullptr);
    if (!d_->c || xcb_connection_has_error(d_->c)) return fail("no X server");

    const xcb_query_extension_reply_t* composite = xcb_get_extension_data(d_->c, &xcb_composite_id);
    if (!composite || !composite->present) return fail("the X server has no Composite");
    const Reply<xcb_composite_query_version_reply_t> version(
        xcb_composite_query_version_reply(d_->c, xcb_composite_query_version(d_->c, 0, 2), nullptr));
    if (!version) return fail("the X server's Composite is too old");

    // Kept offscreen from now on; nothing changes on screen. A window that is gone fails here.
    const Reply<xcb_generic_error_t> err(xcb_request_check(
        d_->c, xcb_composite_redirect_window_checked(d_->c, xcb_window_t(window_), XCB_COMPOSITE_REDIRECT_AUTOMATIC)));
    if (err && err->error_code != XCB_ACCESS) {
        gone_ = true;
        return fail("the window is gone");
    }
    d_->redirected = !err;  // BadAccess: a compositor redirects it already, which serves as well.

    const xcb_query_extension_reply_t* shm = xcb_get_extension_data(d_->c, &xcb_shm_id);
    d_->shm = shm && shm->present;
    return true;
}

QImage X11WindowGrabber::grab() {
    if (!d_ || !d_->c || gone_) return {};
    xcb_connection_t* c = d_->c;
    const auto window = xcb_window_t(window_);

    // Not shown (another workspace, minimized): nothing to read now.
    const Reply<xcb_get_window_attributes_reply_t> attrs(
        xcb_get_window_attributes_reply(c, xcb_get_window_attributes(c, window), nullptr));
    if (!attrs) {
        gone_ = true;
        return {};
    }
    if (attrs->map_state != XCB_MAP_STATE_VIEWABLE) return {};

    const Reply<xcb_get_geometry_reply_t> geo(xcb_get_geometry_reply(c, xcb_get_geometry(c, window), nullptr));
    if (!geo || geo->width == 0 || geo->height == 0 || geo->width > kMaxSide || geo->height > kMaxSide) return {};
    if (geo->depth != 24 && geo->depth != 32) return {};  // 32 bits a pixel; a 16-bit window is not read.
    const int w = geo->width;
    const int h = geo->height;

    // A fresh name for the window's offscreen picture each time: a resize gives it a new one.
    const xcb_pixmap_t pixmap = xcb_generate_id(c);
    const Reply<xcb_generic_error_t> named(xcb_request_check(c, xcb_composite_name_window_pixmap_checked(c, window, pixmap)));
    if (named) return {};

    QImage out;
    const std::size_t bytes = std::size_t(w) * std::size_t(h) * 4;
    if (d_->shm && d_->ensureShm(bytes)) {
        const Reply<xcb_shm_get_image_reply_t> got(xcb_shm_get_image_reply(
            c, xcb_shm_get_image(c, pixmap, 0, 0, uint16_t(w), uint16_t(h), ~0u, XCB_IMAGE_FORMAT_Z_PIXMAP, d_->seg, 0), nullptr));
        if (got) out = QImage(d_->shmData, w, h, w * 4, QImage::Format_RGB32);
    } else {
        const Reply<xcb_get_image_reply_t> got(xcb_get_image_reply(
            c, xcb_get_image(c, XCB_IMAGE_FORMAT_Z_PIXMAP, pixmap, 0, 0, uint16_t(w), uint16_t(h), ~0u), nullptr));
        if (got && std::size_t(xcb_get_image_data_length(got.get())) >= bytes) {
            d_->copy = QByteArray(reinterpret_cast<const char*>(xcb_get_image_data(got.get())), qsizetype(bytes));
            out = QImage(reinterpret_cast<const uchar*>(d_->copy.constData()), w, h, w * 4, QImage::Format_RGB32);
        }
    }
    xcb_free_pixmap(c, pixmap);
    return out;
}

QImage X11WindowGrabber::snapshot(quint64 window, const QSize& box) {
    X11WindowGrabber grabber(window);
    if (!grabber.open()) return {};
    const QImage picture = grabber.grab();
    return picture.isNull() ? QImage() : picture.scaled(box, Qt::KeepAspectRatio, Qt::SmoothTransformation);
}

}

#else

namespace synapsys::voice {

struct X11WindowGrabber::State {};

X11WindowGrabber::X11WindowGrabber(quint64 window) : window_(window) {}
X11WindowGrabber::~X11WindowGrabber() = default;
bool X11WindowGrabber::supported() { return false; }
bool X11WindowGrabber::open(QString* why) {
    if (why) *why = QStringLiteral("no X11 support in this build");
    return false;
}
QImage X11WindowGrabber::grab() { return {}; }
QImage X11WindowGrabber::snapshot(quint64, const QSize&) { return {}; }

}

#endif
