#include "DateTimeFormat.h"

#include <QCoreApplication>
#include <QLocale>
#include <QSettings>
#include <QTimer>

namespace {
    constexpr auto kDateKey = "ui/dateFormat";
    constexpr auto kTimeKey = "ui/timeFormat";

    QString dateKey(DateTimeFormat::DateStyle s) {
        switch (s) {
            case DateTimeFormat::DateStyle::DayMonthYearDots:    return QStringLiteral("dd.MM.yyyy");
            case DateTimeFormat::DateStyle::DayMonthYearSlashes: return QStringLiteral("dd/MM/yyyy");
            case DateTimeFormat::DateStyle::MonthDayYearSlashes: return QStringLiteral("MM/dd/yyyy");
            case DateTimeFormat::DateStyle::YearMonthDay:        return QStringLiteral("yyyy-MM-dd");
        }
        return QStringLiteral("dd.MM.yyyy");
    }
}

DateTimeFormat& DateTimeFormat::instance() {
    static DateTimeFormat* self = new DateTimeFormat;
    return *self;
}

DateTimeFormat::DateTimeFormat() {
    QSettings settings;
    const QString date = settings.value(kDateKey).toString();
    for (auto s : { DateStyle::DayMonthYearDots, DateStyle::DayMonthYearSlashes,
                    DateStyle::MonthDayYearSlashes, DateStyle::YearMonthDay })
        if (dateKey(s) == date) dateStyle_ = s;

    timeStyle_ = settings.value(kTimeKey).toString() == QLatin1String("12h") ? TimeStyle::TwelveHour
                                                                           : TimeStyle::TwentyFourHour;

    midnight_ = new QTimer(this);
    midnight_->setSingleShot(true);
    connect(midnight_, &QTimer::timeout, this, [this] {
        emit changed();
        armMidnight();
    });
    armMidnight();
}

void DateTimeFormat::armMidnight() {
    const QDateTime now = QDateTime::currentDateTime();
    const QDateTime next(now.date().addDays(1), QTime(0, 0, 1));
    midnight_->start(static_cast<int>(std::max<qint64>(1000, now.msecsTo(next))));
}

void DateTimeFormat::setDateStyle(DateStyle style) {
    if (style == dateStyle_) return;

    dateStyle_ = style;
    QSettings().setValue(kDateKey, dateKey(style));
    emit changed();
}

void DateTimeFormat::setTimeStyle(TimeStyle style) {
    if (style == timeStyle_) return;

    timeStyle_ = style;
    QSettings().setValue(kTimeKey, style == TimeStyle::TwelveHour ? QStringLiteral("12h") : QStringLiteral("24h"));
    emit changed();
}

QString DateTimeFormat::formatDate(const QDate& date, DateStyle style) {
    // Fixed patterns rather than the locale's: the whole point of the setting
    // is that the user picks the order, whatever language the interface is in.
    return date.toString(dateKey(style));
}

QString DateTimeFormat::formatTime(const QTime& time) const {
    if (timeStyle_ == TimeStyle::TwelveHour)
        return QLocale(QLocale::English).toString(time, QStringLiteral("h:mm AP"));
    return time.toString(QStringLiteral("HH:mm"));
}

QString DateTimeFormat::datePattern() const {
    return dateKey(dateStyle_);
}

QString DateTimeFormat::timePattern() const {
    return timeStyle_ == TimeStyle::TwelveHour ? QStringLiteral("h:mm AP") : QStringLiteral("HH:mm");
}

QString DateTimeFormat::messageTimestamp(const QDateTime& when) const {
    const QDate today = QDate::currentDate();
    const QDate day = when.date();

    if (day == today) return formatTime(when.time());
    if (day == today.addDays(-1))
        return QCoreApplication::translate("DateTimeFormat", "label.yesterdayAt").arg(formatTime(when.time()));
    return formatDate(day) + QLatin1Char(' ') + formatTime(when.time());
}

QString DateTimeFormat::daySeparator(const QDate& date) const {
    const QDate today = QDate::currentDate();
    if (date == today)               return QCoreApplication::translate("DateTimeFormat", "label.today");
    if (date == today.addDays(-1))   return QCoreApplication::translate("DateTimeFormat", "label.yesterday");
    return QLocale().dayName(date.dayOfWeek()) + QStringLiteral(", ") + formatDate(date);
}
