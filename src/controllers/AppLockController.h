/**
 * @file AppLockController.h
 * @brief The app lock: at the start of a remembered sign-in, and after the idle time.
 * @author SashexSRB
 *
 * Optional, per account on this device (User Settings › Privacy). It asks
 * for the account's password and checks it by opening the vault's password
 * wrap, so it is a real lock: with it on, a remembered sign-in keeps no key
 * that opens the vault without the password (AuthController). Locked while
 * signed in, the session goes on behind the lock, and desktop notifications
 * are held.
 */

#pragma once

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVector>

#include <functional>

class LockPage;
class QTimer;
class QWidget;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class AuthController;
    class ServerListController;
    class UiController;

    /**
     * @class AppLockGate
     * @brief Says when the lock has closed, to whatever was held back while it was up.
     */
    class AppLockGate : public QObject {
        Q_OBJECT

    public:
        static AppLockGate& instance();

    signals:
        /** @brief The lock is up over a session: whatever shows on top of the window must not. */
        void locked();

        /** @brief The lock page is gone; asked again from the event loop, not from inside its teardown. */
        void unlocked();
    };

    /**
     * @class AppLockController
     * @brief Shows the lock when it is due, checks the password off the UI thread, and keeps the lock's settings.
     */
    class AppLockController : public QObject {
        Q_OBJECT

    public:
        AppLockController(UiController* uiController, AuthController* authController,
                          network::SocketManager* socketManager, ServerListController* serverListController,
                          session::ClientSession* session, QObject* parent = nullptr);

        /** @brief Connects to the auth flow, and starts watching for input. Call once. */
        void connectSignals();

        /** @return Whether the lock is showing, so nothing behind it is told of elsewhere. */
        static bool isLocked();

        /**
         * @brief Runs something once the lock is not up: at once if it is not.
         *
         * For what must not be asked of nobody: while the lock covers the
         * window, a question is closed by it and would count as an answer.
         * The callback is not run if the lock is up again by then (it asks
         * again), nor after the context is gone.
         *
         * @param context Whose lifetime the wait belongs to.
         * @param fn What to run.
         */
        static void whenUnlocked(QObject* context, std::function<void()> fn);

        /** @return Whether the lock is on for the account signed in. */
        bool enabled() const;

        /** @return Its idle time in minutes, 0 for only at the start. */
        int idleMinutes() const;

    public slots:
        /**
         * @brief A session started: the idle time counts from now.
         * @param accountId The account signed in.
         */
        void startSession(const QString& accountId);

        /** @brief The session ended: nothing more to lock. */
        void endSession();

        /**
         * @brief Saves the lock's settings for the account signed in, and applies them.
         * @param on Whether the lock is on.
         * @param minutes Its idle time.
         */
        void apply(bool on, int minutes);

        /** @brief Locks now, if a session is up and the lock is on. */
        void lockNow();

    signals:
        /** @brief "Sign out instead" on the lock shown while signed in. */
        void signOutRequested();

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief The lock at the start, before the remembered sign-in goes on. */
        void showLaunchLock(const QString& accountId, const QString& username, const QString& serverName);

        /**
         * @brief Checks a password against the account's vault, off the UI thread.
         * @param page The lock it was typed into.
         * @param accountId The account.
         * @param password The password.
         * @param opened What to do once it opened the vault, with its storage secret.
         */
        void check(LockPage* page, const QString& accountId, const QString& password,
                   std::function<void(const QString& storageSecret)> opened);

        /** @brief Closes what would show over the lock: dialogs, menus, overlays. */
        void clearAbove();

        /** @brief Locks once the idle time has passed. */
        void checkIdle();

        UiController* uiController_;
        AuthController* authController_;
        network::SocketManager* socketManager_;
        ServerListController* serverListController_;
        session::ClientSession* session_;

        /** @brief The account signed in; empty without a session. */
        QString accountId_;

        QPointer<LockPage> page_;
        QTimer* idleCheck_ = nullptr;
        QElapsedTimer lastInput_;

        /** @brief Windows of the app's own hidden while locked, shown again once unlocked. */
        QVector<QPointer<QWidget>> hidden_;

        /** @brief Wrong passwords in a row for an account, and when its next try may be made. */
        struct Attempts {
            int wrong = 0;
            QDeadlineTimer notBefore;
        };

        /** @brief Kept for the run, across locking and unlocking, never written down. */
        QHash<QString, Attempts> attempts_;
    };
}
