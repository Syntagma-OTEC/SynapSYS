/**
 * @file DesktopNotifier.h
 * @brief Shows notifications on the desktop, through whatever the platform offers.
 * @author SashexSRB
 */

#pragma once

#include <QHash>
#include <QObject>
#include <QString>

class QSystemTrayIcon;
class QWidget;

namespace synapsys::ui {

    /** @brief One notification per key, replaced as new ones arrive, and a signal when one is clicked. */
    class DesktopNotifier : public QObject {
        Q_OBJECT
    public:
        /** @brief Builds the notifier and asks the platform what it supports. */
        explicit DesktopNotifier(QWidget* window, QObject* parent = nullptr);

        /** @brief Shows a notification, replacing the last one shown under the same key. */
        void notify(const QString& key, const QString& title, const QString& body);

    signals:
        /** @brief The user clicked a notification. */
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

        /** @brief The icon a notification names, as a file:// URI. */
        QString appIcon();

        /** @brief What appIcon() settled on, once it has. */
        QString appIcon_;

        /** @brief Shows it through the freedesktop service. */
        void notifyDbus(const QString& key, const QString& title, const QString& body);

        /** @brief Shows it as a tray balloon. */
        void notifyTray(const QString& key, const QString& title, const QString& body);
    };

}
