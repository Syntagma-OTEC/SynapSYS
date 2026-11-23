#include "DesktopNotifier.h"
#include "src/content/TextSanitize.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QUrl>
#include <QWidget>

#ifdef SYNAPSYS_HAVE_QTDBUS
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#endif

namespace synapsys::ui {

namespace {
    constexpr const char* kService   = "org.freedesktop.Notifications";
    constexpr const char* kPath      = "/org/freedesktop/Notifications";
    constexpr const char* kInterface = "org.freedesktop.Notifications";
}

DesktopNotifier::DesktopNotifier(QWidget* window, QObject* parent)
    : QObject(parent), window_(window)
{
#ifdef SYNAPSYS_HAVE_QTDBUS
    QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(QString::fromLatin1(kService)).value()) {
        dbus_ = true;

        // Asked once: a service that reads markup would otherwise render
        // whatever tags a message carried, links and images included.
        QDBusMessage ask = QDBusMessage::createMethodCall(kService, kPath, kInterface, QStringLiteral("GetCapabilities"));
        const QDBusReply<QStringList> caps = bus.call(ask, QDBus::Block, 2000);
        bodyMarkup_ = caps.isValid() && caps.value().contains(QStringLiteral("body-markup"));

        bus.connect(kService, kPath, kInterface, QStringLiteral("ActionInvoked"), this, SLOT(onActionInvoked(uint,QString)));
        bus.connect(kService, kPath, kInterface, QStringLiteral("NotificationClosed"), this, SLOT(onNotificationClosed(uint,uint)));
    }
#endif
}

void DesktopNotifier::notify(const QString& key, const QString& rawTitle, const QString& rawBody) {
    // Names and words from other people: nothing that breaks a line, hides
    // or turns text around, whichever way the desktop shows them.
    const QString title = text::withoutControls(rawTitle);
    const QString body = text::withoutControls(rawBody);

    if (dbus_) notifyDbus(key, title, body);
    else if (QSystemTrayIcon::isSystemTrayAvailable() && QSystemTrayIcon::supportsMessages()) notifyTray(key, title, body);

    // Whatever else happened, the taskbar says something is waiting.
    if (window_) QApplication::alert(window_);
}

void DesktopNotifier::notifyDbus(const QString& key, const QString& title, const QString& body) {
#ifdef SYNAPSYS_HAVE_QTDBUS
    QDBusMessage call = QDBusMessage::createMethodCall(kService, kPath, kInterface, QStringLiteral("Notify"));
    QVariantMap hints;
    hints.insert(QStringLiteral("desktop-entry"), QStringLiteral("synapsys"));
    hints.insert(QStringLiteral("category"), QStringLiteral("im.received"));

    // Some services read markup in the title as well as the body, whatever
    // they say; escaped together, neither can carry a tag.
    call << QStringLiteral("SynapSYS")
         << idForKey_.value(key, 0u)
         << appIcon()
         << (bodyMarkup_ ? title.toHtmlEscaped() : title)
         << (bodyMarkup_ ? body.toHtmlEscaped() : body)
         << QStringList{ QStringLiteral("default"), QCoreApplication::translate("DesktopNotifier", "label.notificationOpen") }
         << hints
         << -1;

    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, key](QDBusPendingCallWatcher* w) {
        const QDBusPendingReply<uint> reply = *w;
        if (reply.isValid()) idForKey_.insert(key, reply.value());
        w->deleteLater();
    });
#else
    Q_UNUSED(key) Q_UNUSED(title) Q_UNUSED(body)
#endif
}

QString DesktopNotifier::appIcon() {
    if (!appIcon_.isEmpty()) return appIcon_;
    appIcon_ = QStringLiteral("synapsys");

    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QFile source(QStringLiteral(":/appicon/48.png"));
    if (dir.isEmpty() || !QDir().mkpath(dir) || !source.open(QIODevice::ReadOnly)) return appIcon_;
    const QByteArray png = source.readAll();

    // Written whole or not at all, and again only if it is not this one.
    const QString path = dir + QStringLiteral("/notification-icon.png");
    QFile existing(path);
    if (!existing.open(QIODevice::ReadOnly) || existing.readAll() != png) {
        existing.close();
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly) || out.write(png) != png.size() || !out.commit()) return appIcon_;
    }

    appIcon_ = QUrl::fromLocalFile(path).toString();
    return appIcon_;
}

void DesktopNotifier::notifyTray(const QString& key, const QString& title, const QString& body) {
    if (!tray_) {
        tray_ = new QSystemTrayIcon(qApp->windowIcon(), this);
        tray_->setToolTip(QStringLiteral("SynapSYS"));
        connect(tray_, &QSystemTrayIcon::messageClicked, this, [this] { emit activated(lastTrayKey_); });
        connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger && !lastTrayKey_.isEmpty()) emit activated(lastTrayKey_);
        });
    }

    // A balloon needs its icon shown; it stays, as tray icons do on Windows.
    tray_->show();
    lastTrayKey_ = key;
    tray_->showMessage(title, body, QSystemTrayIcon::Information, 8000);
}

void DesktopNotifier::onActionInvoked(uint id, const QString& action) {
    Q_UNUSED(action)

    // Only ours: the signal is broadcast for every application's notifications.
    const QString key = idForKey_.key(id);
    if (!key.isEmpty()) emit activated(key);
}

void DesktopNotifier::onNotificationClosed(uint id, uint reason) {
    Q_UNUSED(reason)
    const QString key = idForKey_.key(id);
    if (!key.isEmpty()) idForKey_.remove(key);
}

}
