/**
 * @file MyCalendarController.h
 * @brief My calendar on screen: its views, the event open beside them, writing events, and their reminders.
 *
 * The views and the dialog are a calendar channel's; the events are
 * network::PersonalCalendar's, on this device alone. Nothing here sends
 * anything anywhere. Reminders come as a calendar channel's do, and one that
 * fell while the app was closed comes once at the next start.
 *
 * @author SashexSRB
 */

#pragma once

#include "src/network/PersonalCalendar.h"
#include "src/ui/components/elements/Calendar/CalendarView.h"
#include "src/ui/components/elements/Calendar/EventDialog.h"

#include <QDate>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

class PersonalEventPanel;
class QTimer;
namespace Ui { class ChatPage; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

class MessageController;
class NotificationController;
class UiController;

/**
 * @class MyCalendarController
 * @brief Drives My calendar: the Personal tab's calendar rows, its views, its panel, its events and reminders.
 */
class MyCalendarController : public QObject {
    Q_OBJECT

public:
    MyCalendarController(session::ClientSession* session, MessageController* messageController, UiController* uiController,
                         NotificationController* notifications, Ui::ChatPage* ui, QObject* parent = nullptr);

    /** @brief Follows the calendar, the bar, the views and the session. Call once. */
    void connectSignals();

    /** @brief Shows My calendar in the middle, an occurrence of an event open beside it if one is named. */
    void open(const QString& eventId = QString(), qint64 occurrence = 0);

private:
    bool isOpen() const;
    void placeChanged(bool open);
    void refreshBar();
    void refreshView();
    void refreshPanel();
    void refreshUpcoming();
    void select(const QString& eventId, qint64 occurrence);
    void newEvent(const QDate& day, const QTime& time = QTime());
    void editOpen();
    void deleteOpen();
    void showEventMenu(const QString& eventId, qint64 occurrence, const QPoint& at);
    void showDayMenu(const QDate& day, const QTime& time, const QPoint& at);

    /** @brief Writes an event from the dialog's values: a new one when @p id is empty. */
    void save(const QString& id, const EventDialog::Values& v);

    /** @brief Sets a timer for each reminder due in the next two days; tells once of any missed since the last. */
    void scheduleReminders();
    void remind(const QString& eventId, qint64 occurrence);

    QPair<qint64, qint64> spanMs() const;
    QString spanText() const;
    CalendarView::Occurrence occurrenceOf(const network::PersonalCalendar::Event& e, qint64 start) const;
    QString whenText(const network::PersonalCalendar::Event& e, qint64 occurrence) const;
    QString bylineOf(const network::PersonalCalendar::Event& e) const;
    QString reminderLine(const network::PersonalCalendar::Event& e, qint64 occurrence) const;

    /** @return The next occurrences from now, soonest first. */
    QVector<QPair<QString, qint64>> upcoming(int most) const;

    /** @return "Today", "Tomorrow", a weekday this week, or "14 Nov". */
    static QString shortDay(const QDate& day);

    QString text(const char* key) const;

    session::ClientSession* session_ = nullptr;
    MessageController* messageController_ = nullptr;
    UiController* uiController_ = nullptr;
    NotificationController* notifications_ = nullptr;
    Ui::ChatPage* ui_ = nullptr;
    PersonalEventPanel* panel_ = nullptr;
    QPointer<EventDialog> dialog_;

    CalendarView::Mode mode_ = CalendarView::Mode::Month;
    QDate anchor_;
    QString openId_;              ///< The event open in the panel; empty for none.
    qint64 openOccurrence_ = 0;

    QHash<QString, QTimer*> timers_;   ///< "event|occurrence" -> its reminder.
    QTimer* reschedule_ = nullptr;     ///< Reminders looked at again, and the rows' "Today" kept true.
};

}
