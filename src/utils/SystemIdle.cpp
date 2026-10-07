#include "SystemIdle.h"

#if defined(Q_OS_WIN)
#include <windows.h>
#elif defined(Q_OS_MACOS)
#include <ApplicationServices/ApplicationServices.h>
#elif defined(SYNAPSYS_HAVE_QTDBUS)
#include <QDBusConnection>
#include <QDBusMessage>
#include <QVariant>
#endif

namespace synapsys::utils {

#if defined(SYNAPSYS_HAVE_QTDBUS) && !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
namespace {
    /** @brief Which desktop interface answered, so the others are not asked every time. */
    enum class Source { Unknown, Mutter, ScreenSaver, None };

    /**
     * @brief One D-Bus call, waited for briefly: this runs on the UI thread.
     * @return The number it answered, or -1.
     */
    qint64 ask(const char* service, const char* path, const char* interface, const char* method) {
        const QDBusMessage call = QDBusMessage::createMethodCall(
            QLatin1String(service), QLatin1String(path), QLatin1String(interface), QLatin1String(method));
        const QDBusMessage reply = QDBusConnection::sessionBus().call(call, QDBus::Block, 250);
        if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) return -1;

        bool ok = false;
        const qint64 value = reply.arguments().first().toLongLong(&ok);
        return ok && value >= 0 ? value : -1;
    }
}
#endif

qint64 systemIdleMs() {
#if defined(Q_OS_WIN)
    LASTINPUTINFO info{};
    info.cbSize = sizeof(info);
    if (!GetLastInputInfo(&info)) return -1;

    // Both wrap at the same 49.7 days, so their difference is right across a wrap.
    return static_cast<qint64>(static_cast<DWORD>(GetTickCount() - info.dwTime));
#elif defined(Q_OS_MACOS)
    const double seconds = CGEventSourceSecondsSinceLastEventType(kCGEventSourceStateCombinedSessionState,
                                                                  kCGAnyInputEventType);
    return seconds >= 0 ? static_cast<qint64>(seconds * 1000.0) : -1;
#elif defined(SYNAPSYS_HAVE_QTDBUS)
    static Source source = Source::Unknown;

    if (source == Source::Unknown || source == Source::Mutter) {
        const qint64 ms = ask("org.gnome.Mutter.IdleMonitor", "/org/gnome/Mutter/IdleMonitor/Core",
                              "org.gnome.Mutter.IdleMonitor", "GetIdletime");
        if (ms >= 0) { source = Source::Mutter; return ms; }
        if (source == Source::Mutter) return -1;
    }

    if (source == Source::Unknown || source == Source::ScreenSaver) {
        // In milliseconds, as KDE answers it.
        const qint64 ms = ask("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver",
                              "org.freedesktop.ScreenSaver", "GetSessionIdleTime");
        if (ms >= 0) { source = Source::ScreenSaver; return ms; }
        if (source == Source::ScreenSaver) return -1;
    }

    source = Source::None;
    return -1;
#else
    return -1;
#endif
}

}
