/**
 * @file CalendarView.h
 * @brief What a calendar channel shows in the middle: a month, a week, or what is coming.
 * @author SashexSRB
 *
 * The month is a grid of days, each with its events as pills, today outlined;
 * the week, a column a day with its events where their hours are; the agenda,
 * the days coming with what happens on each. An event is shown as each of its
 * occurrences in the time shown, in this device's time; one that lasts all
 * day, on its days where it was made. What to show comes from the controller;
 * what is done here is only asked for.
 */

#pragma once

#include "src/ui/base/rows/ServerIcon.h"

#include <QColor>
#include <QDate>
#include <QString>
#include <QVector>
#include <QWidget>

class QScrollArea;
class QStackedWidget;
class QLabel;
class QPushButton;
class CalendarMonth;
class CalendarWeek;
class CalendarWeekHeader;
class CalendarAgenda;

/**
 * @class CalendarView
 * @brief A calendar's events, by month, by week, or as a list of what is coming.
 */
class CalendarView : public QWidget {
    Q_OBJECT
public:
    /** @brief The views it has, in the order the bar offers them. */
    enum class Mode { Month, Week, Agenda };

    /** @brief One occurrence of an event, as shown. */
    struct Occurrence {
        QString eventId;
        qint64  start = 0;
        qint64  end = 0;
        bool    allDay = false;
        QDate   firstDay;     ///< The days it is on, in this device's time; for one all day, where it was made.
        QDate   lastDay;
        QString title;
        QColor  colour;
        int     going = 0;
        QString mine;         ///< What this account said: "going", "maybe", "cant"; empty for nothing.
        QString place;        ///< The call it happens in, "Lounge › Raid team"; empty for none.
        bool    placeStreaming = false;
        bool    joinOpen = false; ///< Near enough to its start, and not over, to be joined.
        bool    mayJoin = false;  ///< This account may connect there.
        synapsys::ui::ServerFace server; ///< My calendar's copy of a server's event: that server, in a square before it.
    };

    /** @brief An occurrence near enough to be joined, for the line over the calendar. */
    struct Soon {
        QString eventId;      ///< Empty for none: the line is hidden.
        qint64  occurrence = 0;
        QString title;
        QString when;         ///< "starts in 5 minutes", "is on now".
        bool    streaming = false;
        bool    mayJoin = false;
    };

    explicit CalendarView(QWidget* parent = nullptr);

    /**
     * @brief Shows these occurrences.
     * @param items What happens in the time shown, in any order.
     * @param anchor A day of the month shown, the first of the week, or the first the agenda lists.
     */
    void setOccurrences(const QVector<Occurrence>& items, const QDate& anchor);

    /** @brief Which view it shows. */
    void setMode(Mode mode);
    Mode mode() const { return mode_; }

    /** @brief Marks the occurrence open in the panel; an empty id for none. */
    void setSelected(const QString& eventId, qint64 occurrence);

    /** @brief Words in place of the events: why there are none to show. Empty shows them. */
    void showMessage(const QString& words);

    /** @brief The line over the calendar for what is about to start, or none. */
    void setSoon(const Soon& soon);

    /** @return The first and last days a view of @p mode around @p anchor shows, in this device's time. */
    static QPair<QDate, QDate> span(Mode mode, const QDate& anchor);

    /** @return The first day of the week @p day is in, as this device's locale has weeks start. */
    static QDate weekStart(const QDate& day);

signals:
    /** @brief An occurrence was clicked. */
    void occurrenceActivated(const QString& eventId, qint64 occurrence);

    /** @brief An occurrence was right-clicked, at @p globalPos. */
    void occurrenceContextRequested(const QString& eventId, qint64 occurrence, const QPoint& globalPos);

    /** @brief An empty part of a day was right-clicked: @p time is the hour in the week's grid, invalid elsewhere. */
    void dayContextRequested(const QDate& day, const QTime& time, const QPoint& globalPos);

    /** @brief An empty part of a day was double-clicked: an event on it, if one may be added. */
    void dayActivated(const QDate& day);

    /** @brief A day's "+ more" was clicked: its week, to see all of it. */
    void dayMoreRequested(const QDate& day);

    /** @brief An occurrence's Join was clicked: into the call it happens in. */
    void joinRequested(const QString& eventId, qint64 occurrence);

private:
    QStackedWidget* pages_ = nullptr;
    CalendarMonth*  month_ = nullptr;
    QWidget*        weekPage_ = nullptr;
    CalendarWeekHeader* weekHeader_ = nullptr;
    QScrollArea*    weekScroll_ = nullptr;
    CalendarWeek*   week_ = nullptr;
    QScrollArea*    agendaScroll_ = nullptr;
    CalendarAgenda* agenda_ = nullptr;
    QLabel*         message_ = nullptr;
    QWidget*        soon_ = nullptr;
    QLabel*         soonTitle_ = nullptr;
    QLabel*         soonWhen_ = nullptr;
    QPushButton*    soonJoin_ = nullptr;
    Soon            soonShown_;

    QVector<Occurrence> items_;
    QDate anchor_;
    QDate weekScrolled_;     ///< The week last opened at the morning.
    Mode mode_ = Mode::Month;
    QString selectedId_;
    qint64 selectedAt_ = 0;

    friend class CalendarMonth;
    friend class CalendarWeek;
    friend class CalendarWeekHeader;
    friend class CalendarAgenda;
};
