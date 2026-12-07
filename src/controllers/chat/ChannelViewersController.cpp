#include "ChannelViewersController.h"

#include "MessageController.h"
#include "ThreadController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/people/UsersTreeView.h"
#include "ui_chatPage.h"

#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

ChannelViewersController::ChannelViewersController(Ui::ChatPage* ui, MessageController* messageController,
                                                   network::SocketManager* socketManager, session::ClientSession* session,
                                                   ThreadController* threads, QObject* parent)
    : QObject(parent),
      ui_(ui),
      messageController_(messageController),
      socketManager_(socketManager),
      session_(session),
      threads_(threads)
{
    Q_ASSERT(ui_);
    Q_ASSERT(messageController_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(session_);
    Q_ASSERT(threads_);

    refresh_ = new QTimer(this);
    refresh_->setSingleShot(true);
    refresh_->setInterval(kRefreshDelayMs);
    connect(refresh_, &QTimer::timeout, this, &ChannelViewersController::ask);
}

void ChannelViewersController::connectSignals() {
    // Opening a channel, a thread or a conversation: asked at once.
    connect(session_, &session::ClientSession::currentChannelChanged, this, &ChannelViewersController::followOpen);
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, &ChannelViewersController::followOpen);
    connect(threads_, &ThreadController::openChanged, this, &ChannelViewersController::followOpen);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        inFlight_.clear();
        showEveryone();
    });

    // A new connection answers nothing the last one asked.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] { inFlight_.clear(); });

    // What may change who sees it: asked again, once a burst of them is over.
    connect(messageController_, &MessageController::channelsLoaded, this, &ChannelViewersController::askLater);
    connect(messageController_, &MessageController::rolesReceived, this, &ChannelViewersController::askLater);
    connect(messageController_, &MessageController::memberRolesChanged, this, &ChannelViewersController::askLater);

    connect(messageController_, &MessageController::channelViewersAnswered, this, &ChannelViewersController::onAnswer);
}

quint64 ChannelViewersController::shownChannel() const {
    if (!session_->isAuthenticated() || !session_->currentDmPeerId().isEmpty()) return 0;

    const quint64 thread = threads_->openThreadId();
    return thread != 0 ? thread : session_->currentChannelId();
}

void ChannelViewersController::followOpen() {
    const quint64 open = shownChannel();
    if (open == asked_) return;

    if (open == 0) showEveryone();
    else ask();
}

void ChannelViewersController::ask() {
    refresh_->stop();

    const quint64 open = shownChannel();
    if (open == 0) {
        showEveryone();
        return;
    }

    // One question per channel at a time: a change while it is out asks once more after.
    if (open != asked_) askAgain_ = false;
    asked_ = open;
    if (inFlight_.contains(open)) {
        askAgain_ = true;
        return;
    }

    // The list stays as it is until the answer comes.
    inFlight_.insert(open);
    socketManager_->sendRequest(MAGIC_CHANNEL_VIEWERS, { { "channelId", QString::number(open) } });
}

void ChannelViewersController::askLater() {
    if (shownChannel() != 0 && !refresh_->isActive()) refresh_->start(kRefreshDelayMs);
}

void ChannelViewersController::onAnswer(const QString& channelId, const QJsonObject& answer) {
    const quint64 answered = channelId.toULongLong();
    inFlight_.remove(answered);

    // An answer for what was open before is of no use now.
    if (asked_ == 0 || answered != asked_ || asked_ != shownChannel()) return;

    // Asked too often: the list stays as it is, and asks again once it may.
    if (answer.value(QLatin1String("error")).toString() == QLatin1String("RATE_LIMITED")) {
        askAgain_ = false;
        refresh_->start(std::clamp(answer.value(QLatin1String("retryAfterSeconds")).toInt(), 1, 60) * 1000);
        return;
    }

    // Any other refusal shows everyone, as it did before there was a filter.
    list()->setViewers(ChannelViewersProxy::Filter::fromAnswer(answer));

    if (askAgain_) {
        askAgain_ = false;
        askLater();
    }
}

void ChannelViewersController::showEveryone() {
    refresh_->stop();
    asked_ = 0;
    askAgain_ = false;
    list()->setViewers({});
}

UsersTreeView* ChannelViewersController::list() const {
    return static_cast<UsersTreeView*>(ui_->usrTreeView);
}

} // namespace synapsys::controller
