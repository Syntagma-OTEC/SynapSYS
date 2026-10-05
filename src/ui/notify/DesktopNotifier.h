/**
 * @file DesktopNotifier.h
 * @brief Shows notifications on the desktop, through whatever the platform offers.
 * @author SashexSRB
 *
 * On Linux, the freedesktop notification service over D-Bus: no tray icon
 * needed, and a click comes back as an action. Elsewhere, or without D-Bus,
 * a tray icon's balloon, which on Windows is a toast. Either way the
 * taskbar entry is flagged as well.
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QString>

class QSystemTrayIcon;
class QWidget;

namespace synapsys::ui {

    /**
     * @class DesktopNotifier
     * @brief One notification per key, replaced as new ones arrive, and a signal when one is clicked.
     */
    class DesktopNotifier : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the notifier and asks the platform what it supports.
         * @param window The window to flag on the taskbar and bring back on a click.
         * @param parent Qt parent object.
         */
        explicit DesktopNotifier(QWidget* window, QObject* parent = nullptr);

        /**
         * @brief Shows a notification, replacing the last one shown under the same key.
         * @param key What it is about, e.g. one channel; comes back in activated().
         * @param title The first line, plain text.
         * @param body The text beneath it, plain text; escaped where the service reads markup.
         */
        void notify(const QString& key, const QString& title, const QString& body);

    signals:
        /**
         * @brief The user clicked a notification.
         * @param key The key it was shown under.
         */
        void activated(const QString& key);

    private slots:
        /** @brief A freedesktop notification's action was invoked. */
        void onActionInvoked(uint id, const QString& action);

        /** @brief A freedesktop notification went away. */
        void onNotificationClosed(uint id, uint reason);

    private:
        /** @brief The window to flag and bring back. */
        QWidget* window_;

        /** @brief Whether the freedesktop service is reachable. */
        bool dbus_ = false;

        /** @brief Whether the service reads a subset of HTML in the body. */
        bool bodyMarkup_ = false;

        /** @brief The service's id for the notification shown under each key. */
        QHash<QString, uint> idForKey_;

        /** @brief The fallback tray icon, created on first use. */
        QSystemTrayIcon* tray_ = nullptr;

        /** @brief The key of the last balloon shown, since a balloon click carries none. */
        QString lastTrayKey_;

        /**
         * @brief The icon a notification names, as a file:// URI.
         *
         * The small one, written once to the cache folder: a name looked up
         * in the icon theme may resolve to the largest size there is, which
         * some notification services show as it is. The theme name if the
         * file cannot be written.
         */
        QString appIcon();

        /** @brief What appIcon() settled on, once it has. */
        QString appIcon_;

        /** @brief Shows it through the freedesktop service. */
        void notifyDbus(const QString& key, const QString& title, const QString& body);

        /** @brief Shows it as a tray balloon. */
        void notifyTray(const QString& key, const QString& title, const QString& body);
    };

}
