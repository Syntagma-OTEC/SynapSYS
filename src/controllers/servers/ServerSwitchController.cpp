#include "ServerSwitchController.h"

#include "src/controllers/session/AuthController.h"
#include "src/controllers/chat/MessageController.h"
#include "ServerListController.h"
#include "src/controllers/core/UiController.h"
#include "src/network/ServerAddress.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/dialogs/ServerSignInDialog.h"
#include "src/ui/components/elements/ServerSwitch/SwitchingPanel.h"
#include "src/ui/components/elements/Sidebar/ServerHeader.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QDateTime>

namespace {
    /** @brief One switch at most every 2 s: a key held down does not hop through every server. */
    constexpr qint64 kSwitchGapMs = 2000;

    QString words(const char* key) {
        return QCoreApplication::translate("ServerSwitchController", key);
    }
}

namespace synapsys::controller {

ServerSwitchController::ServerSwitchController(AuthController* auth, ServerListController* servers,
                                               network::SocketManager* socketManager, MessageController* messageController,
                                               session::ClientSession* session, UiController* uiController,
                                               ui::IUserPrompts* prompts, QWidget* window, QObject* parent)
    : QObject(parent), auth_(auth), servers_(servers), socketManager_(socketManager), messageController_(messageController),
      session_(session), uiController_(uiController), prompts_(prompts), window_(window) {}

void ServerSwitchController::connectSignals() {
    // In: the switch is done, and the server left is the one Ctrl+Tab goes back to.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] {
        if (state_ != State::Connecting) return;
        if (!homeward_) previous_ = from_.id;
        finish();
    });

    // Whatever ends the sign-in under way before it is in. Not what the switch itself ends on purpose (quiet_).
    // Gone on to only after the signal: the socket that tells is still being torn down, and a connection started
    // from inside it would be torn down with it. An answer for an attempt since given up is let go.
    auto ended = [this] {
        if (state_ != State::Connecting || quiet_) return;
        const quint64 attempt = attempt_;
        QMetaObject::invokeMethod(this, [this, attempt] {
            if (state_ == State::Connecting && attempt == attempt_) failed();
        }, Qt::QueuedConnection);
    };
    connect(messageController_, &MessageController::loginFailed, this, ended);
    connect(socketManager_, &network::SocketManager::serverUnreachable, this, ended);
    connect(socketManager_, &network::SocketManager::serverIdentityChanged, this, ended);
    connect(socketManager_, &network::SocketManager::connectionEnded, this, ended);

    connect(uiController_->chatPage()->switchingPanel(), &SwitchingPanel::backRequested, this, [this] {
        if (state_ != State::Connecting || homeward_) return;
        state_ = State::Returning;
        quiet_ = true;
        socketManager_->disconnectFromServer();
        quiet_ = false;
        goHome();
    });
}

QVector<model::SavedServer> ServerSwitchController::servers() const {
    return servers_->serverManager().servers();
}

QString ServerSwitchController::currentServerId() const {
    return session_->isAuthenticated() ? socketManager_->connectedServerId() : QString();
}

QString ServerSwitchController::nameOf(const model::SavedServer& server) {
    return text::serverName(server.name.isEmpty() ? server.host : server.name);
}

void ServerSwitchController::switchTo(const QString& serverId) {
    // A second press while one is under way, or right after one, is let go.
    if (state_ != State::Idle) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - lastSwitchMs_ < kSwitchGapMs) return;

    const QString here = currentServerId();
    model::SavedServer to;
    model::SavedServer from;
    if (here.isEmpty() || serverId == here || !servers_->serverManager().find(serverId, to)
        || !servers_->serverManager().find(here, from))
        return;

    // Busy from here on: the question below and the keyring may each wait in an event loop of their own,
    // and a second press meanwhile must not start a switch beside this one.
    state_ = State::Asking;

    // Voice, a call or a live stream ends with the switch: asked first. One call: a name holding "%2" stays a name.
    const QString place = hooks_.callPlace ? hooks_.callPlace() : QString();
    if (!place.isEmpty()) {
        const bool go = prompts_->confirmChoice(words("messageBox.leaveVoice.title"),
                                                words("messageBox.leaveVoice.body").arg(place, nameOf(from), nameOf(to)),
                                                words("button.leaveAndSwitch"), words("button.stay"));
        if (!go || currentServerId() != here) {
            state_ = State::Idle;
            return;
        }
    }

    // Read from the keyring before anything is left: a sign-in the settings still name but the keyring lost asks for the password.
    from_ = from;
    const bool resumable = AuthController::resumable(serverId);
    if (currentServerId() != here || !servers_->serverManager().find(serverId, to)) {
        state_ = State::Idle;
        return;
    }
    if (resumable) begin(to, AuthController::savedSignIn(serverId).username, QString(), true);
    else askPassword(to, false);
}

void ServerSwitchController::switchToNth(int n) {
    const QVector<model::SavedServer> list = servers();
    if (n >= 1 && n <= list.size()) switchTo(list.at(n - 1).id);
}

void ServerSwitchController::switchBack() {
    if (!previous_.isEmpty()) switchTo(previous_);
}

void ServerSwitchController::begin(const model::SavedServer& to, const QString& username, const QString& password, bool remember) {
    state_ = State::Connecting;
    ++attempt_;
    homeward_ = false;
    to_ = to;
    lastSwitchMs_ = QDateTime::currentMSecsSinceEpoch();
    emit switchingChanged(true);

    // The session left ends here, on purpose: its connection's end is not this switch failing.
    quiet_ = true;
    if (hooks_.callPlace && !hooks_.callPlace().isEmpty() && hooks_.leaveCall) hooks_.leaveCall();
    if (hooks_.leave) hooks_.leave();
    quiet_ = false;

    const bool saved = password.isEmpty();
    showStep(to, words("label.switchingTo").arg(nameOf(to)),
             saved ? words("label.switchingWithSaved") : words("label.switchingSigningIn"), true);

    // Starting the connection ends any before it: that end is not this one's either.
    quiet_ = true;
    const bool started = saved ? auth_->resumeOn(to.id) : auth_->signInTo(to.id, username, password, remember);
    quiet_ = false;

    if (!started) failed();
}

void ServerSwitchController::failed() {
    // Not even back: the sign-in page, as Disconnect leaves it.
    if (homeward_) {
        finish();
        if (hooks_.toSignInPage) hooks_.toSignInPage();
        return;
    }

    state_ = State::Returning;
    quiet_ = true;
    socketManager_->disconnectFromServer();
    quiet_ = false;
    goHome();
}

void ServerSwitchController::goHome() {
    homeward_ = true;
    const QString title = words("label.switchingBackTo").arg(nameOf(from_));

    // With its saved sign-in, straight back; there is no way back from the way back.
    if (AuthController::resumable(from_.id)) {
        showStep(from_, title, words("label.switchingWithSaved"), false);
        state_ = State::Connecting;
        ++attempt_;
        quiet_ = true;
        const bool started = auth_->resumeOn(from_.id);
        quiet_ = false;
        if (started) return;
    }

    showStep(from_, title, words("label.switchingNeedsPassword"), false);
    askPassword(from_, true);
}

void ServerSwitchController::askPassword(const model::SavedServer& server, bool returning) {
    state_ = State::Asking;
    const network::ServerAddress address{ server.host, server.port };
    auto* dialog = new ServerSignInDialog(returning ? ServerSignInDialog::Reason::Return : ServerSignInDialog::Reason::Switch,
                                          nameOf(server), address.text(), returning ? nameOf(to_) : nameOf(from_),
                                          AuthController::savedSignIn(server.id).username);

    connect(dialog, &QDialog::finished, this, [this, dialog, server, returning](int result) {
        // Not now: staying where one is, or, on the way back, the sign-in page. Nor for a session that ended
        // while it was open: there is nothing left to switch from.
        if (!returning && currentServerId() != from_.id) {
            state_ = State::Idle;
            return;
        }
        if (result != QDialog::Accepted) {
            if (!returning) {
                state_ = State::Idle;
                return;
            }
            finish();
            if (hooks_.toSignInPage) hooks_.toSignInPage();
            return;
        }

        // Not wiped here: the connection holds the same text until the server has proved itself, and wipes it then.
        const QString username = dialog->username();
        const QString password = dialog->takePassword();
        const bool remember = dialog->remember();
        if (!returning) {
            begin(server, username, password, remember);
            return;
        }

        state_ = State::Connecting;
        ++attempt_;
        quiet_ = true;
        const bool started = auth_->signInTo(server.id, username, password, remember);
        quiet_ = false;
        if (!started) failed();
    });

    // Kept over the end of the session: on the way back there is none.
    ui::OverlayOptions options;
    options.scope = ui::Scope::App;
    options.heading = false;
    if (window_) ui::Overlay::open(dialog, window_, options);
    else delete dialog;
}

void ServerSwitchController::showStep(const model::SavedServer& server, const QString& title, const QString& line, bool withBack) {
    ChatPage* page = uiController_->chatPage();
    page->serverHeader()->setServer(nameOf(server), server.iconBase64);
    page->serverHeader()->setMessage(QString());
    page->showSwitching(title, line, withBack ? words("button.backTo").arg(nameOf(from_)) : QString());
}

void ServerSwitchController::finish() {
    state_ = State::Idle;
    homeward_ = false;
    uiController_->chatPage()->endSwitching();
    emit switchingChanged(false);
}

}
