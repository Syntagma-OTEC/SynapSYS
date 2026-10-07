#include "TypingController.h"

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/controllers/MessageController.h"
#include "ui_chatPage.h"

namespace synapsys::controller {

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
}

void TypingController::onInputTextChanged() {
    if (session_->currentChannelId() == 0) return;
    // A draft coming back, or going away with its channel, is not typing.
    if (ui_->inputMessage->isSettingTextQuietly()) return;

    const QString channelIdStr = QString::number(session_->currentChannelId());
    const bool empty = ui_->inputMessage->toPlainText().trimmed().isEmpty();

    if (empty) {
        if (amTyping_) {
            amTyping_ = false;
            socketManager_->sendTypingStatus(channelIdStr, false);
        }
        if (typingIdleTimer_) typingIdleTimer_->stop();
        return;
    }

    if (!amTyping_) {
        amTyping_ =  true;
        socketManager_->sendTypingStatus(channelIdStr, true);
    }

    if (!typingIdleTimer_) {
        typingIdleTimer_ = new QTimer(this);
        typingIdleTimer_->setSingleShot(true);
        connect(typingIdleTimer_, &QTimer::timeout, this, [this]() {
            if (amTyping_ && session_->currentChannelId() != 0) {
                amTyping_ = false;
                socketManager_->sendTypingStatus(QString::number(session_->currentChannelId()), false);
            }
        });
    }

    typingIdleTimer_->start(3000); // stop broadcasting "typing" after 3s of no keystrokes
}

void TypingController::onTypingStatusChanged(const QString& channelId, const QString& username, bool isTyping) {
    if (channelId.toULongLong() != session_->currentChannelId()) return; // only care about the active channel
    if (username == session_->user().username()) return; // ignore self, defensive

    if (isTyping) {
        if (!remoteTypingTimers_.contains(username)) {
            auto* t = new QTimer(this);
            t->setSingleShot(true);
            connect(t, &QTimer::timeout, this, [this, username]() {
                if (auto* timer = remoteTypingTimers_.take(username))
                    timer->deleteLater();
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
    }

    updateTypingIndicatorLabel();
}

void TypingController::updateTypingIndicatorLabel() {
    QStringList names = remoteTypingTimers_.keys();
    names.sort();

    QString text;
    if (names.isEmpty()) {
        // leave empty
    } else if (names.size() == 1) {
        text = QString("%1 is typing...").arg(names[0]);
    } else if (names.size() == 2) {
        text = QString("%1 and %2 are typing...").arg(names[0], names[1]);
    } else {
        text = QString("Several people are typing...");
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
    updateTypingIndicatorLabel();
}

void TypingController::resetAll() {
    amTyping_ = false;
    if (typingIdleTimer_) typingIdleTimer_->stop();
    clearTypingIndicators();
}

} // namespace synapsys::controller