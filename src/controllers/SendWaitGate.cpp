/**
 * @file SendWaitGate.cpp
 * @brief When a send that has not gone through yet shows as waiting.
 * @author SashexSRB
 */
#include "SendWaitGate.h"

#include <QTimer>

#include <algorithm>

namespace synapsys::controller {

SendWaitGate::SendWaitGate(QObject* parent) : QObject(parent), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &SendWaitGate::due);
}

void SendWaitGate::wakeFor(qint64 sentMs, qint64 nowMs) {
    if (shown(sentMs, nowMs)) return;

    // A little after it turns old enough, so the check then finds it shown; the youngest send sets the time.
    const qint64 left = std::clamp<qint64>(kShownAfterMs - (nowMs - sentMs), 0, kShownAfterMs) + 20;
    if (!timer_->isActive() || timer_->remainingTime() > left) timer_->start(int(left));
}

}
