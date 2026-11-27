#include "ReminderClock.h"

#include <QDateTime>
#include <QTimer>

#include <algorithm>
#include <tuple>

namespace synapsys::controller {

ReminderClock::ReminderClock(QObject* parent) : QObject(parent), timer_(new QTimer(this)) {
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, &ReminderClock::fire);
}

void ReminderClock::set(const QString& key, qint64 atMs, const QVariant& data) {
    wakes_.insert(key, { atMs, data });
    arm();
}

void ReminderClock::drop(const QString& prefix) {
    wakes_.removeIf([&prefix](const auto& it) { return it.key().startsWith(prefix); });
    arm();
}

void ReminderClock::arm() {
    const auto next = std::min_element(wakes_.cbegin(), wakes_.cend(), [](const auto& a, const auto& b) { return a.first < b.first; });
    // Looked at again at least hourly: a QTimer cannot wait for weeks.
    if (next == wakes_.cend()) timer_->stop();
    else timer_->start(static_cast<int>(std::clamp<qint64>(next->first - QDateTime::currentMSecsSinceEpoch(), 0, 3600 * 1000)));
}

void ReminderClock::fire() {
    // Taken out first: whoever is told may set or drop keys meanwhile.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVector<std::tuple<qint64, QString, QVariant>> come;
    for (auto it = wakes_.cbegin(); it != wakes_.cend(); ++it)
        if (it->first <= now) come.append({ it->first, it.key(), it->second });
    std::sort(come.begin(), come.end(), [](const auto& a, const auto& b) { return std::get<0>(a) < std::get<0>(b); });
    for (const auto& c : std::as_const(come)) wakes_.remove(std::get<1>(c));
    for (const auto& c : std::as_const(come)) emit due(std::get<1>(c), std::get<2>(c));
    arm();
}

}
