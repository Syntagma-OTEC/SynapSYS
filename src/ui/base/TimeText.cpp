/**
 * @file TimeText.cpp
 * @brief Implementation of TimeText.h.
 * @author SashexSRB
 */

#include "TimeText.h"

#include "src/prefs/DateTimeFormat.h"

#include <QDateTime>

#include <algorithm>

namespace synapsys::ui {

QString TimeText::ago(qint64 ms) {
    if (ms <= 0) return {};

    const QDateTime when = QDateTime::fromMSecsSinceEpoch(ms);
    const QDateTime now = QDateTime::currentDateTime();
    const qint64 seconds = std::max<qint64>(0, when.secsTo(now));
    if (seconds < 60) return tr("label.justNow");
    if (seconds < 3600) return tr("label.minutesAgo").arg(seconds / 60);

    const qint64 days = when.date().daysTo(now.date());
    if (days <= 0) return tr("label.hoursAgo").arg(seconds / 3600);
    if (days == 1) return tr("label.yesterday");
    if (days < 7) return tr("label.daysAgo").arg(days);
    return DateTimeFormat::instance().formatDate(when.date());
}

QString TimeText::length(qint64 seconds) {
    if (seconds < 60) return seconds == 1 ? tr("label.oneSecond") : tr("label.seconds").arg(seconds);
    if (seconds % 86400 == 0) return seconds == 86400 ? tr("label.oneDay") : tr("label.days").arg(seconds / 86400);
    if (seconds % 3600 == 0) return seconds == 3600 ? tr("label.oneHour") : tr("label.hours").arg(seconds / 3600);
    const qint64 minutes = std::max<qint64>(1, seconds / 60);
    return minutes == 1 ? tr("label.oneMinute") : tr("label.minutes").arg(minutes);
}

QString TimeText::shortLength(qint64 ms) {
    const qint64 seconds = std::max<qint64>(1, (ms + 999) / 1000);
    if (seconds < 60) return tr("label.shortSeconds").arg(seconds);
    if (seconds < 3600) return tr("label.shortMinutes").arg((seconds + 59) / 60);
    if (seconds < 2 * 86400) return tr("label.shortHours").arg((seconds + 3599) / 3600);
    return tr("label.shortDays").arg((seconds + 86399) / 86400);
}

}
