#include "TypingController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "MessageController.h"
#include "ui_chatPage.h"

#include <QCoreApplication>

namespace synapsys::controller {

namespace {
    /** @brief Most people shown as typing at once; see onTypingStatusChanged(). */
    constexpr int kMaxTrackedTypists = 50;
}

TypingController::TypingController(
    Ui::ChatPage*          ui,
    MessageController*       messageController,
    network::SocketManager*  socketManager,
    session::ClientSession*  session,
    QObject*                 parent
)
    : QObject(parent),
      ui_(ui),
      messageController_(messageController),
      socketManager_(socketManager),
      session_(session)
{
    Q_ASSERT(ui_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);
}

void TypingController::connectSignals() {
    connect(ui_->inputMessage, &QTextEdit::textChanged, this, &TypingController::onInputTextChanged);
    connect(messageController_, &MessageController::typingStatusChanged, this, &TypingController::onTypingStatusChanged);

    // Leaving a channel ends typing in it at once, not when the idle timer would have.
    connect(session_, &session::ClientSession::currentChannelChanged, this, &TypingController::stopTyping);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, &TypingController::stopTyping);

    // Where typing is shown, the server is told, so typing elsewhere is not sent here.
    connect(session_, &session::ClientSession::currentChannelChanged, this, &TypingController::sayWhatIsShown);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, &TypingController::sayWhatIsShown);
    // A new connection knows nothing of what the last one showed.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] {
        saidViewing_ = 0;
        sayWhatIsShown();
    });
}

void TypingController::sayWhatIsShown() {
    const quint64 shown = session_->currentDmPeerId().isEmpty() ? session_->currentChannelId() : 0;
    if (shown == saidViewing_) return;

    saidViewing_ = shown;
    socketManager_->sendRequest(Magic::Viewing, { { "channelId", QString::number(shown) } });
}

void TypingController::stopTyping() {
    if (typingIdleTimer_) typingIdleTimer_->stop();
    if (!amTyping_) return;

    amTyping_ = false;
    socketManager_->sendRequest(Magic::TypingStop, { { "channelId", typingChannel_ } });
}

void TypingController::onInputTextChanged() {
    if (session_->currentChannelId() == 0) return;
    // A draft coming back, or going away with its channel, is not typing.
    if (ui_->inputMessage->isSettingTextQuietly()) return;

    const QString channelIdStr = QString::number(session_->currentChannelId());
    const bool empty = ui_->inputMessage->toPlainText().trimmed().isEmpty();

    if (empty) {
        stopTyping();
        return;
    }

    // Typing that began elsewhere ends there before it starts here.
    if (amTyping_ && typingChannel_ != channelIdStr) stopTyping();

    if (!amTyping_) {
        amTyping_ = true;
        typingChannel_ = channelIdStr;
        socketManager_->sendRequest(Magic::TypingStart, { { "channelId", channelIdStr } });
    }

    if (!typingIdleTimer_) {
        typingIdleTimer_ = new QTimer(this);
        typingIdleTimer_->setSingleShot(true);
        connect(typingIdleTimer_, &QTimer::timeout, this, &TypingController::stopTyping);
    }

    typingIdleTimer_->start(3000); // stop broadcasting "typing" after 3s of no keystrokes
}

void TypingController::onTypingStatusChanged(const QString& channelId, const QString& username, const QString& shownName, bool isTyping) {
    if (!session_->isOpenChannel(channelId)) return; // only the open channel's, never a conversation's
    if (username == session_->user().username()) return; // ignore self, defensive

    if (isTyping) {
        // A timer per name: the server could name thousands. Past a few
        // dozen the label says "several" anyway, so the rest are not tracked.
        if (!remoteTypingTimers_.contains(username) && remoteTypingTimers_.size() >= kMaxTrackedTypists) return;

        shownNames_.insert(username, shownName.isEmpty() ? username : shownName);
        if (!remoteTypingTimers_.contains(username)) {
            auto* t = new QTimer(this);
            t->setSingleShot(true);
            connect(t, &QTimer::timeout, this, [this, username]() {
                if (auto* timer = remoteTypingTimers_.take(username))
                    timer->deleteLater();
                shownNames_.remove(username);
                updateTypingIndicatorLabel();
            });
            remoteTypingTimers_.insert(username, t);
        }
        // Auto-expires if STOP is never received (e.g. the other client crashed).
        remoteTypingTimers_[username]->start(6000);
    } else {
        if (auto* timer = remoteTypingTimers_.take(username)) {
            timer->stop();
            timer->deleteLater();
        }
        shownNames_.remove(username);
    }

    updateTypingIndicatorLabel();
}

void TypingController::updateTypingIndicatorLabel() {
    QStringList names;
    for (const QString& username : remoteTypingTimers_.keys()) names << shownNames_.value(username, username);
    names.sort(Qt::CaseInsensitive);

    // One call to arg() each: a name with "%1" in it stays a name.
    QString text;
    if (names.isEmpty()) {
        // leave empty
    } else if (names.size() == 1) {
        text = QCoreApplication::translate("TypingController", "label.oneTyping").arg(names[0]);
    } else if (names.size() == 2) {
        text = QCoreApplication::translate("TypingController", "label.twoTyping").arg(names[0], names[1]);
    } else {
        text = QCoreApplication::translate("TypingController", "label.severalTyping");
    }

    ui_->lblTypingIndicator->setText(text);
    ui_->lblTypingIndicator->setVisible(!text.isEmpty());
}

void TypingController::clearTypingIndicators() {
    for (auto* timer : std::as_const(remoteTypingTimers_)) {
        timer->stop();
        timer->deleteLater();
    }

    remoteTypingTimers_.clear();
    shownNames_.clear();
    updateTypingIndicatorLabel();
}

void TypingController::resetAll() {
    amTyping_ = false;
    if (typingIdleTimer_) typingIdleTimer_->stop();
    clearTypingIndicators();
}

} // namespace synapsys::controller