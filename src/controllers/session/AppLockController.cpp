/**
 * @file AppLockController.cpp
 * @brief Implementation of AppLockController.h.
 * @author SashexSRB
 */

#include "AppLockController.h"

#include "AuthController.h"
#include "src/controllers/servers/ServerListController.h"
#include "src/controllers/core/UiController.h"
#include "src/vault/LocalVault.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/pages/startup/LockPage.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/shell/PageStack.h"
#include "src/ui/pages/login/LoginPage.h"
#include "src/prefs/AppLockSettings.h"
#include "src/crypto/AuthUtils.h"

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

AppLockGate& AppLockGate::instance() {
    static AppLockGate gate;
    return gate;
}

bool AppLockController::isLocked() {
    return s_locked;
}

void AppLockController::whenUnlocked(QObject* context, std::function<void()> fn) {
    if (!s_locked) {
        fn();
        return;
    }

    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(&AppLockGate::instance(), &AppLockGate::unlocked, context, [connection, fn = std::move(fn)] {
        // Locked again before this ran: waits for the next time.
        if (s_locked) return;

        QObject::disconnect(*connection);
        fn();
    });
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
    emit AppLockGate::instance().locked();
    connect(page, &QObject::destroyed, this, [this] {
        s_locked = false;
        lastInput_.restart();

        // What was hidden comes back with the window.
        for (const QPointer<QWidget>& w : std::as_const(hidden_))
            if (w) w->show();
        hidden_.clear();

        QMetaObject::invokeMethod(&AppLockGate::instance(), &AppLockGate::unlocked, Qt::QueuedConnection);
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
    connect(page, &QObject::destroyed, this, [] {
        s_locked = false;
        QMetaObject::invokeMethod(&AppLockGate::instance(), &AppLockGate::unlocked, Qt::QueuedConnection);
    });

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
    // After a few wrong ones in a row each try waits twice as long as the
    // one before, and a try made too soon is not checked at all: guessing at
    // an unattended window costs time, not just one derivation each.
    const Attempts& before = attempts_.value(accountId);
    if (!before.notBefore.hasExpired() && before.wrong > utils::appLock::kFreeTries) {
        const int left = int((before.notBefore.remainingTime() + 999) / 1000);
        page->setBusy(false, LockPage::tr("label.lockedOut").arg(left));
        return;
    }

    // Derived here, so the password itself goes no further.
    auto secret = std::make_shared<QString>(storageSecretFor(password));
    QPointer<LockPage> guard(page);

    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, guard, secret, opened, accountId] {
        watcher->deleteLater();
        const bool ok = watcher->result();

        // Counted whether or not the page is still there: a sign-out and a
        // new lock must not give the guesses back.
        if (ok) {
            attempts_.remove(accountId);
        } else {
            Attempts& a = attempts_[accountId];
            ++a.wrong;
            const int wait = utils::appLock::waitSeconds(a.wrong);
            if (wait > 0) a.notBefore.setRemainingTime(qint64(wait) * 1000);
        }

        // Gone meanwhile: signed out, or the session ended.
        if (!guard) {
            wipeString(*secret);
            return;
        }

        if (ok) {
            opened(*secret);
        } else {
            const int wait = utils::appLock::waitSeconds(attempts_.value(accountId).wrong);
            guard->setBusy(false, wait > 0 ? LockPage::tr("label.lockedOut").arg(wait) : LockPage::tr("label.wrongPassword"));
        }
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
