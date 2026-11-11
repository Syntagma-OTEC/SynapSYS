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
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>

class EventPanel;
class QMenu;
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

    /**
     * @brief The way back to where a copy came from.
     * @param mayOpen Whether this is on that server, and may see that channel.
     * @param openOnServer Opens that calendar channel at the event.
     * @param openNote Shows a notebook at a note.
     */
    /** @brief "Add to my calendar" from a note: the dialog, filled from the note, the event remembering it. */
    void newFromNote(const QString& notebookId, const QString& noteId);

    void setWaysBack(std::function<bool(const QString& serverId, const QString& channelId)> mayOpen,
                     std::function<void(const QString& channelId, const QString& eventId, qint64 occurrence)> openOnServer,
                     std::function<void(const QString& notebookId, const QString& noteId)> openNote);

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

    /** @brief The open event's reminder, picked from a menu at @p at, as a calendar channel's is. */
    void pickReminder(const QPoint& at);

    /** @return "Reminder 1 hour before", as a calendar channel's panel says it; "No reminder" for none. */
    static QString reminderWords(int minutes);

    /** @brief My calendar's ⋯: import, export, and the copies of each server's events. */
    void fillMenu(QMenu* menu);
    void importFile();
    void importPath(const QString& path);

    /** @brief A calendar file of the open event, or of every event; picked where to. */
    void exportEvents(bool all);
    void removeServer(const QString& serverId, const QString& name);

    /** @return "Changed on Syntagma: now starts 19:30.", or what else changed. */
    QString changeWords(const network::PersonalCalendar::Event& e, const QJsonObject& pending) const;

    /** @brief Writes an event from the dialog's values: a new one when @p id is empty. */
    void save(const QString& id, const EventDialog::Values& v);

    /** @brief Sets a timer for each reminder due in the next two days; tells once of any missed since the last. */
    void scheduleReminders();
    void remind(const QString& eventId, qint64 occurrence);

    /** @return Whether @p e is a copy whose event its server deleted, and not kept as one's own since. */
    static bool deletedOnServer(const network::PersonalCalendar::Event& e);

    QPair<qint64, qint64> spanMs() const;
    QString spanText() const;
    CalendarView::Occurrence occurrenceOf(const network::PersonalCalendar::Event& e, qint64 start) const;
    QString whenText(const network::PersonalCalendar::Event& e, qint64 occurrence) const;
    QString bylineOf(const network::PersonalCalendar::Event& e) const;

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
    EventPanel* panel_ = nullptr;
    QPointer<EventDialog> dialog_;

    CalendarView::Mode mode_ = CalendarView::Mode::Month;
    QDate anchor_;
    QString openId_;              ///< The event open in the panel; empty for none.
    qint64 openOccurrence_ = 0;

    QHash<QString, QTimer*> timers_;   ///< "event|occurrence" -> its reminder.
    std::function<bool(const QString&, const QString&)> mayOpen_;
    std::function<void(const QString&, const QString&, qint64)> openOnServer_;
    std::function<void(const QString&, const QString&)> openNote_;
    QJsonObject pendingSource_;        ///< Where the event being written comes from; see newFromNote().
    QTimer* reschedule_ = nullptr;     ///< Reminders looked at again, and the rows' "Today" kept true.
    QTimer* refreshSoon_ = nullptr;    ///< One refresh for however many changes came together.
    bool writeFailedShown_ = false;    ///< The notice that a write failed, once a run.
};

}
