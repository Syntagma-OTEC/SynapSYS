/**
 * @file MyCalendarSource.h
 * @brief My calendar as a CalendarSource: written, kept and reminded of on this device alone; nothing here sends anything.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/CalendarSource.h"
#include "src/store/PersonalCalendar.h"

#include <QJsonObject>
#include <QPointer>
#include <QSet>

#include <functional>

class EventPanel;
class QMenu;
class QTimer;
namespace Ui { class ChatPage; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

class CalendarController;
class MessageController;
class NotificationController;
class ReminderClock;
class UiController;

/** @brief My calendar as a CalendarSource: the Personal tab's calendar rows, its events, copies and reminders. */
class MyCalendarSource : public QObject, public CalendarSource {
    Q_OBJECT

public:
    MyCalendarSource(session::ClientSession* session, MessageController* messageController, UiController* uiController,
                         NotificationController* notifications, Ui::ChatPage* ui, QObject* parent = nullptr);

    /** @brief Follows the calendar, the bar, the views and the session. Call once. */
    void connectSignals();

    /** @brief Shows My calendar in the middle, an occurrence of an event open beside it if one is named. */
    void open(const QString& eventId = QString(), qint64 occurrence = 0);

    /** @brief "Add to my calendar" from a note: the dialog, filled from the note, the event remembering it. */
    void newFromNote(const QString& notebookId, const QString& noteId);

    /** @brief The ways back to where a copy came from: may it be opened, open it on its server, show its note. */
    void setWaysBack(std::function<bool(const QString& serverId, const QString& channelId)> mayOpen,
                     std::function<void(const QString& channelId, const QString& eventId, qint64 occurrence)> openOnServer,
                     std::function<void(const QString& notebookId, const QString& noteId)> openNote);

    bool isShown() const override;
    QVector<CalendarView::Occurrence> occurrences(qint64 fromMs, qint64 toMs) const override;
    bool fillPanel(const QString& eventId, qint64 occurrence, EventPanel::Data& d) const override;
    bool mayCreate() const override;
    void create(EventDialog::Values start) override;
    bool mayChange(const QString& eventId) const override { return network::PersonalCalendar::instance().event(eventId); }
    void edit(const QString& eventId) override;
    QPair<QString, QString> deleteQuestion(const QString& eventId) const override;
    void remove(const QString& eventId) override;
    int reminder(const QString& eventId) const override;
    void setReminder(const QString& eventId, int minutes) override;
    QVector<int> reminderChoices() const override;

private:
    void placeChanged(bool open);
    void refreshUpcoming();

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
    CalendarController* calendar_ = nullptr;
    QPointer<EventDialog> dialog_;

    ReminderClock* clock_ = nullptr;   ///< "event|occurrence" -> when to remind of it.
    std::function<bool(const QString&, const QString&)> mayOpen_;
    std::function<void(const QString&, const QString&, qint64)> openOnServer_;
    std::function<void(const QString&, const QString&)> openNote_;
    QJsonObject pendingSource_;        ///< Where the event being written comes from; see newFromNote().
    QTimer* reschedule_ = nullptr;     ///< Reminders looked at again, and the rows' "Today" kept true.
    QTimer* refreshSoon_ = nullptr;    ///< One refresh for however many changes came together.
    bool writeFailedShown_ = false;    ///< The notice that a write failed, once a run.
};

}
