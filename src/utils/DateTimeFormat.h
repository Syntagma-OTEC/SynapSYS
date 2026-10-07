/**
 * @file DateTimeFormat.h
 * @brief How dates and times are written in the message list, as the user chose.
 * @author SashexSRB
 *
 * One place for the rules: a message from today shows only its
 * time, one from yesterday says so, and anything older shows its date; days
 * are separated by "Today", "Yesterday" or "Monday, 28.09.2026". The date and
 * time styles are a preference of this device, kept in the settings file.
 * Everything here takes local time; callers convert from the UTC the wire uses.
 */

#pragma once

#include <QDateTime>
#include <QObject>
#include <QStringList>

class QTimer;

/**
 * @class DateTimeFormat
 * @brief The chosen date and time styles, and the strings built from them.
 */
class DateTimeFormat : public QObject {
    Q_OBJECT

public:
    /** @brief How a date is written. */
    enum class DateStyle { DayMonthYearDots, DayMonthYearSlashes, MonthDayYearSlashes, YearMonthDay };

    /** @brief How a time is written. */
    enum class TimeStyle { TwentyFourHour, TwelveHour };

    /**
     * @brief The one instance, created on first use.
     * @return It.
     */
    static DateTimeFormat& instance();

    /** @return The date style in use. */
    DateStyle dateStyle() const { return dateStyle_; }

    /** @return The time style in use. */
    TimeStyle timeStyle() const { return timeStyle_; }

    /**
     * @brief Changes the date style and remembers it.
     * @param style The new style.
     */
    void setDateStyle(DateStyle style);

    /**
     * @brief Changes the time style and remembers it.
     * @param style The new style.
     */
    void setTimeStyle(TimeStyle style);

    /**
     * @brief A date in the chosen style.
     * @param date The date.
     * @return The date as text.
     */
    QString formatDate(const QDate& date) const { return formatDate(date, dateStyle_); }

    /**
     * @brief A date in a given style, for showing the choices.
     * @param date The date.
     * @param style The style.
     * @return The date as text.
     */
    static QString formatDate(const QDate& date, DateStyle style);

    /**
     * @brief A time in the chosen style.
     * @param time The time.
     * @return The time as text.
     */
    QString formatTime(const QTime& time) const;

    /** @return How the chosen style writes a date, as a QDateTimeEdit display format. */
    QString datePattern() const;

    /** @return How the chosen style writes a time, as a QDateTimeEdit display format. */
    QString timePattern() const;

    /**
     * @brief What a message's header shows.
     * @param when When it was sent, in local time.
     * @return The time alone for today, "Yesterday at …" for yesterday, date and time otherwise.
     */
    QString messageTimestamp(const QDateTime& when) const;

    /**
     * @brief The label on the separator before the first message of a day.
     * @param date The day, in local time.
     * @return "Today", "Yesterday", or the weekday and the date.
     */
    QString daySeparator(const QDate& date) const;

signals:
    /** @brief The styles changed, or the day did: everything built from them is stale. */
    void changed();

private:
    DateTimeFormat();

    /** @brief Schedules changed() for just after the next midnight, when "Today" moves on. */
    void armMidnight();

    DateStyle dateStyle_ = DateStyle::DayMonthYearDots;
    TimeStyle timeStyle_ = TimeStyle::TwentyFourHour;
    QTimer*   midnight_  = nullptr;
};
