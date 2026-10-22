/**
 * @file AppLockController.cpp
 * @brief Implementation of AppLockController.h.
 * @author SashexSRB
 */

#include "AppLockController.h"

#include "src/controllers/AuthController.h"
#include "src/controllers/ServerListController.h"
#include "src/controllers/UiController.h"
#include "src/network/LocalVault.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/pages/LockPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/pages/PageStack.h"
#include "src/ui/pages/LoginPage.h"
#include "src/utils/AppLockSettings.h"
#include "src/utils/AuthUtils.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFutureWatcher>
#include <QMenu>
#include <QTimer>
#include <QtConcurrent>

#include <sodium.h>

#include <memory>

namespace synapsys::controller {

namespace {
    /** @brief How often the idle time is looked at; a lock comes at most this late. */
    constexpr int kIdleCheckMs = 5000;

    bool s_locked = false;

    void wipeString(QString& s) {
        s.fill(QChar(u'0'));
        s.clear();
    }
}

AppLockController::AppLockController(UiController* uiController, AuthController* authController,
                                     network::SocketManager* socketManager, ServerListController* serverListController,
                                     session::ClientSession* session, QObject* parent)
    : QObject(parent), uiController_(uiController), authController_(authController), socketManager_(socketManager),
      serverListController_(serverListController), session_(session) {}

void AppLockController::connectSignals() {
    connect(authController_, &AuthController::launchLocked, this, &AppLockController::showLaunchLock);

    // Every input anywhere in the app counts as being there.
    qApp->installEventFilter(this);
    lastInput_.start();

    idleCheck_ = new QTimer(this);
    idleCheck_->setInterval(kIdleCheckMs);
    connect(idleCheck_, &QTimer::timeout, this, &AppLockController::checkIdle);
}

bool AppLockController::isLocked() {
    return s_locked;
}

bool AppLockController::enabled() const {
    return utils::appLock::enabled(accountId_);
}

int AppLockController::idleMinutes() const {
    return utils::appLock::idleMinutes(accountId_);
}

void AppLockController::startSession(const QString& accountId) {
    accountId_ = accountId;
    lastInput_.restart();
    idleCheck_->start();
}

void AppLockController::endSession() {
    accountId_.clear();
    idleCheck_->stop();

    // A lock shown while signed in goes with the session; the one at the
    // start has no session yet, and stays for its password.
    if (page_ && page_->scope() == ui::Scope::Session) uiController_->pages()->close(page_, true);
}

void AppLockController::apply(bool on, int minutes) {
    if (accountId_.isEmpty()) return;

    utils::appLock::store(accountId_, on, minutes);
    authController_->setRememberedLoginLocked(accountId_, on, session_->dmMasterKey());
    lastInput_.restart();
}

void AppLockController::checkIdle() {
    if (page_ || accountId_.isEmpty() || !enabled()) return;

    const int minutes = idleMinutes();
    if (minutes > 0 && lastInput_.elapsed() >= qint64(minutes) * 60 * 1000) lockNow();
}

void AppLockController::lockNow() {
    if (page_ || accountId_.isEmpty() || !enabled()) return;

    model::SavedServer server;
    QString serverName;
    if (serverListController_->serverManager().find(socketManager_->connectedServerId(), server))
        serverName = server.name.isEmpty() ? server.host : server.name;

    clearAbove();

    auto* page = new LockPage(ui::Scope::Session, session_->user().username(), serverName);
    page_ = page;
    s_locked = true;
    connect(page, &QObject::destroyed, this, [this] {
        s_locked = false;
        lastInput_.restart();

        // What was hidden comes back with the window.
        for (const QPointer<QWidget>& w : std::as_const(hidden_))
            if (w) w->show();
        hidden_.clear();
    });

    const QString accountId = accountId_;
    connect(page, &LockPage::unlockRequested, this, [this, page, accountId](const QString& password) {
        check(page, accountId, password, [this, page](const QString&) {
            uiController_->pages()->close(page, true);
        });
    });
    connect(page, &LockPage::signOutRequested, this, [this, page] {
        uiController_->pages()->close(page, true);
        emit signOutRequested();
    });

    uiController_->pages()->openPinned(page);
}

void AppLockController::showLaunchLock(const QString& accountId, const QString& username, const QString& serverName) {
    if (page_) return;

    auto* page = new LockPage(ui::Scope::App, username, serverName);
    page_ = page;
    s_locked = true;
    connect(page, &QObject::destroyed, this, [] { s_locked = false; });

    // Once the password opens the vault, the remembered sign-in goes on
    // with it, as a sign-in with the password does.
    connect(page, &LockPage::unlockRequested, this, [this, page, accountId](const QString& password) {
        check(page, accountId, password, [this, page](const QString& storageSecret) {
            uiController_->pages()->close(page, true);
            authController_->resumeUnlocked(storageSecret);
        });
    });

    // The login page, as after signing out: the remembered sign-in stays for the next start.
    connect(page, &LockPage::signOutRequested, this, [this, page] {
        uiController_->pages()->close(page, true);
    });

    uiController_->pages()->openPinned(page);
}

void AppLockController::check(LockPage* page, const QString& accountId, const QString& password,
                              std::function<void(const QString& storageSecret)> opened) {
    // Derived here, so the password itself goes no further.
    auto secret = std::make_shared<QString>(storageSecretFor(password));
    QPointer<LockPage> guard(page);

    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, guard, secret, opened] {
        watcher->deleteLater();
        const bool ok = watcher->result();

        // Gone meanwhile: signed out, or the session ended.
        if (!guard) {
            wipeString(*secret);
            return;
        }

        if (ok) opened(*secret);
        else guard->setBusy(false, LockPage::tr("label.wrongPassword"));
        wipeString(*secret);
    });

    // Argon2id: well under a second, but not on the UI thread.
    watcher->setFuture(QtConcurrent::run([accountId, secret] {
        try {
            QByteArray key = network::LocalVault::openWithPassword(accountId, *secret);
            const bool ok = !key.isEmpty();
            if (ok) sodium_memzero(key.data(), static_cast<size_t>(key.size()));
            return ok;
        } catch (const std::exception& e) {
            qWarning() << "App lock: could not check the password:" << e.what();
            return false;
        }
    }));
}

void AppLockController::clearAbove() {
    QWidget* window = uiController_->loginPage()->window();

    // In the window: the overlays, cancelled as Esc would, so a dialog in one still says it finished.
    for (ui::Overlay* overlay : window->findChildren<ui::Overlay*>(Qt::FindDirectChildrenOnly)) overlay->dismiss();

    // Menus that are open, and dialogs in windows of their own: cancelled.
    while (QWidget* popup = QApplication::activePopupWidget()) {
        if (!popup->close()) break;
    }
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w == window || !w->isVisible()) continue;
        if (auto* dialog = qobject_cast<QDialog*>(w)) {
            dialog->reject();
        } else if (w->isWindow() && !(w->windowType() == Qt::ToolTip)) {
            // Anything else of the app's own, out of sight until it unlocks.
            w->hide();
            hidden_.append(w);
        }
    }
}

bool AppLockController::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
    case QEvent::KeyPress:
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::Wheel:
    case QEvent::TouchBegin:
        lastInput_.restart();
        break;

    // Behind the lock, no shortcut reaches what it covers.
    case QEvent::Shortcut:
        if (s_locked) return true;
        break;

    // Nor does anything new open over it: an overlay that shows meanwhile is closed.
    case QEvent::Show:
        if (s_locked && qobject_cast<ui::Overlay*>(watched))
            QMetaObject::invokeMethod(watched, [o = QPointer<QObject>(watched)] {
                if (auto* overlay = qobject_cast<ui::Overlay*>(o.data())) overlay->dismiss();
            }, Qt::QueuedConnection);
        break;

    default:
        break;
    }
    return QObject::eventFilter(watched, event);
}
}
