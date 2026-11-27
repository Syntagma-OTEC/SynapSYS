/**
 * @file CalendarController.h
 * @brief One calendar shown: its views, stepping through them, the event open beside it; what it holds is its source's.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/channels/calendar/CalendarView.h"

#include <QObject>

class ChatPage;
class EventPanel;

namespace synapsys::controller {

    class CalendarSource;

    /** @brief The one controller both calendars share, one for each view: a channel's and My calendar's. */
    class CalendarController : public QObject {
        Q_OBJECT

    public:
        /** @brief For @p source's events in @p view, its panel @p panel, the bar's buttons owned as @p owner. */
        CalendarController(CalendarSource* source, ChatPage* page, CalendarView* view, EventPanel* panel, const char* owner,
                           QObject* parent = nullptr);

        /** @brief Connects the bar, the view and the panel. Call once. */
        void connectSignals();

        CalendarView::Mode mode() const { return mode_; }
        QDate anchor() const { return anchor_; }
        QString openId() const { return openId_; }
        qint64 openOccurrence() const { return openOccurrence_; }

        /** @brief Shows @p mode around @p anchor, the bar's views and words with it, and asks the source for it. */
        void showAt(CalendarView::Mode mode, const QDate& anchor);

        /** @return What was drawn: the source's occurrences in the span shown. */
        QVector<CalendarView::Occurrence> refreshView();

        /** @brief The open event's panel, beside the calendar while one is open. */
        void refreshPanel();

        /** @brief Opens @p eventId's @p occurrence beside the calendar; empty for none. */
        void select(const QString& eventId, qint64 occurrence);

        /** @brief A new event on @p day: at @p time; else the next whole hour today, seven in the evening on another day. */
        void newEvent(const QDate& day, const QTime& time = QTime());

    private:
        void pickReminder(const QPoint& at);
        void deleteOpen();
        void showEventMenu(const QString& eventId, qint64 occurrence, const QPoint& at);
        void showDayMenu(const QDate& day, const QTime& time, const QPoint& at);

        CalendarSource* source_;
        ChatPage* page_;
        CalendarView* view_;
        EventPanel* panel_;
        const char* owner_;
        CalendarView::Mode mode_ = CalendarView::Mode::Month;
        QDate anchor_ = QDate::currentDate();
        QString openId_;
        qint64 openOccurrence_ = 0;
    };
}
