#include "LoadingController.h"

#include "src/controllers/MessageController.h"
#include "src/controllers/UiController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/elements/BusyOverlay/BusyOverlay.h"
#include "src/ui/pages/ChatPage.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QTimer>

namespace synapsys::controller {

namespace {
    /** @brief Longest either overlay waits for what it is waiting for. */
    constexpr int kGiveUpMs = 15000;

    QString text(const char* key) { return QCoreApplication::translate("LoadingController", key); }
}

LoadingController::LoadingController(UiController* uiController, MessageController* messageController,
                                     network::SocketManager* socketManager, session::ClientSession* session,
                                     QObject* parent)
    : QObject(parent), messageController_(messageController), socketManager_(socketManager), session_(session) {
    ChatPage* page = uiController->chatPage();
    sessionOverlay_ = new BusyOverlay(page);
    history_ = new BusyOverlay(page->form()->listMessages, BusyOverlay::Backdrop::Panel);

    sessionTimeout_ = new QTimer(this);
    sessionTimeout_->setSingleShot(true);
    sessionTimeout_->setInterval(kGiveUpMs);
    connect(sessionTimeout_, &QTimer::timeout, this, [this] {
        channelsIn_ = membersIn_ = true;
        if (sessionOverlay_) sessionOverlay_->stop();
    });

    historyTimeout_ = new QTimer(this);
    historyTimeout_->setSingleShot(true);
    historyTimeout_->setInterval(kGiveUpMs);
    connect(historyTimeout_, &QTimer::timeout, this, [this] {
        awaitedChannel_ = 0;
        if (history_) history_->stop();
    });

    // --- A login, or the re-login after a reconnect -------------------------
    connect(messageController_, &MessageController::loginSuccessful, this, [this](const User& user) {
        // The forced password page covers everything, and nothing else loads until it is done.
        if (user.mustChangePassword()) {
            if (sessionOverlay_) sessionOverlay_->stop();
            return;
        }

        channelsIn_ = membersIn_ = false;
        if (sessionOverlay_) sessionOverlay_->clearAction();

        // At once: the chat is never shown before it is filled in.
        if (sessionOverlay_) sessionOverlay_->start(text("label.loadingServer"), 0, false);
        sessionTimeout_->start();
    });
    connect(messageController_, &MessageController::channelsLoaded, this, [this] {
        channelsIn_ = true;
        finishSessionIfLoaded();
    });
    connect(messageController_, &MessageController::userListUpdated, this, [this] {
        membersIn_ = true;
        finishSessionIfLoaded();
    });

    // --- A lost connection ---------------------------------------------------
    connect(socketManager_, &network::SocketManager::reconnecting, this, [this](int attempt, int maxAttempts, int) {
        sessionTimeout_->stop();
        if (history_) history_->stop();
        awaitedChannel_ = 0;
        if (sessionOverlay_) sessionOverlay_->start(text("label.reconnecting").arg(attempt).arg(maxAttempts), 0);
        if (sessionOverlay_) sessionOverlay_->setAction(text("button.disconnect"), [this] { emit disconnectRequested(); });
    });
    connect(socketManager_, &network::SocketManager::reconnectAbandoned, this, &LoadingController::stopAll);
    // A retry that met what no retry changes ends the waiting too.
    connect(socketManager_, &network::SocketManager::serverUnreachable, this, &LoadingController::stopAll);
    connect(session_, &session::ClientSession::cleared, this, &LoadingController::stopAll);

    // --- One channel's messages ----------------------------------------------
    // Only what the server sends: a conversation's history is on this device.
    connect(session_, &session::ClientSession::currentChannelChanged, this, [this](quint64 channelId) {
        awaitedChannel_ = channelId;
        // Only a channel shown as its messages waits for a page of them.
        if (channelId == 0 || !socketManager_->isConnected()
            || !synapsys::model::listsMessages(session_->channelType(channelId))) {
            awaitedChannel_ = 0;
            historyTimeout_->stop();
            if (history_) history_->stop();
            return;
        }
        if (history_) history_->start(QString(), 150);
        historyTimeout_->start();
    });

    auto historyAnswered = [this](const QString& channelId) {
        if (awaitedChannel_ == 0 || channelId.toULongLong() != awaitedChannel_) return;
        awaitedChannel_ = 0;
        historyTimeout_->stop();
        if (history_) history_->stop();
    };

    // Either answer: the server marks every page with where it starts, the
    // first one too, so a first page can arrive as an older one.
    connect(messageController_, &MessageController::channelHistoryReceived, this,
            [historyAnswered](const QString& channelId, const QVector<synapsys::model::Message>&, bool) { historyAnswered(channelId); });
    connect(messageController_, &MessageController::olderMessagesReceived, this,
            [historyAnswered](const QString& channelId, const QVector<synapsys::model::Message>&, bool) { historyAnswered(channelId); });
    connect(messageController_, &MessageController::channelHistoryFailed, this,
            [historyAnswered](const QString& channelId, const QString&, int) { historyAnswered(channelId); });
}

void LoadingController::finishSessionIfLoaded() {
    if (!channelsIn_ || !membersIn_) return;

    sessionTimeout_->stop();
    if (sessionOverlay_) sessionOverlay_->clearAction();
    if (sessionOverlay_) sessionOverlay_->stop();
}

void LoadingController::stopAll() {
    channelsIn_ = membersIn_ = true;
    awaitedChannel_ = 0;
    sessionTimeout_->stop();
    historyTimeout_->stop();
    if (sessionOverlay_) sessionOverlay_->clearAction();
    if (sessionOverlay_) sessionOverlay_->stop();
    if (history_) history_->stop();
}

}
