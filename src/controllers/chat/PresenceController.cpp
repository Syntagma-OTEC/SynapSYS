#include "PresenceController.h"

#include "MessageController.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/platform/SystemIdle.h"

#include <QCoreApplication>
#include <QEvent>
#include <QJsonObject>
#include <QTimer>

namespace synapsys::controller {

namespace {
    /** @brief How often the idle time is read; coming back is noticed sooner, at the first input. */
    constexpr int kCheckIntervalMs = 15 * 1000;
}

PresenceController::PresenceController(MessageController* messageController, network::SocketManager* socketManager,
                                       session::ClientSession* session, QObject* parent)
    : QObject(parent), messageController_(messageController), socketManager_(socketManager), session_(session),
      idleSource_(&utils::systemIdleMs)
{
    Q_ASSERT(messageController_ && socketManager_ && session_);

    sinceInput_.start();

    timer_ = new QTimer(this);
    timer_->setInterval(kCheckIntervalMs);
    connect(timer_, &QTimer::timeout, this, &PresenceController::checkIdle);
    timer_->start();

    if (QCoreApplication::instance()) QCoreApplication::instance()->installEventFilter(this);
}

void PresenceController::connectSignals() {
    connect(messageController_, &MessageController::presenceChoiceReceived, this, [this](const QString& name) {
        session_->setPresenceChoice(model::presenceFromName(name).value_or(model::Presence::Online));
    });

    // A new session starts as not away on the server; if this device already is, it says so.
    connect(messageController_, &MessageController::loginSuccessful, this, [this] {
        QMetaObject::invokeMethod(this, [this] {
            checkIdle();
            if (session_->isAway()) socketManager_->sendRequest(MAGIC_PRESENCE_SET, { { "away", true } });
        }, Qt::QueuedConnection);
    });
}

void PresenceController::choose(model::Presence choice) {
    if (!session_->isAuthenticated()) return;
    session_->setPresenceChoice(choice);
    socketManager_->sendRequest(MAGIC_PRESENCE_SET, { { "choice", model::presenceName(choice) } });
}

qint64 PresenceController::idleMs() const {
    const qint64 system = idleSource_ ? idleSource_() : -1;
    return system >= 0 ? system : sinceInput_.elapsed();
}

void PresenceController::checkIdle() {
    if (!session_->isAuthenticated()) return;
    const bool away = idleMs() >= thresholdMs_;
    if (away == session_->isAway()) return;
    session_->setAway(away);
    socketManager_->sendRequest(MAGIC_PRESENCE_SET, { { "away", away } });
}

bool PresenceController::eventFilter(QObject* watched, QEvent* event) {
    switch (event->type()) {
        case QEvent::KeyPress:
        case QEvent::MouseButtonPress:
        case QEvent::MouseMove:
        case QEvent::Wheel:
        case QEvent::TouchBegin:
            sinceInput_.restart();
            // Back at the first touch, not at the next reading.
            // Once, however many movements arrive before it runs.
            if (session_->isAway() && !recheckQueued_) {
                recheckQueued_ = true;
                QMetaObject::invokeMethod(this, [this] {
                    recheckQueued_ = false;
                    checkIdle();
                }, Qt::QueuedConnection);
            }
            break;
        default:
            break;
    }
    return QObject::eventFilter(watched, event);
}

}
