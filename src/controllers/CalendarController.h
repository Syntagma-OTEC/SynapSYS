/**
 * @file CalendarController.h
 * @brief Calendar channels: their month, week and agenda, an event open beside them, answering it, and reminders.
 * @author SashexSRB
 *
 * An event's title and words are sealed under the channel's key, and opened
 * here; when it happens is the server's to list. What is shown is the span
 * the view covers, asked for again as it moves. Answering an event that asks
 * something asks it first; the written answers are sealed too.
 *
 * Reminders are this device's alone: which events to remind of, and how long
 * before, are kept here and never sent. While the client runs it looks at
 * the next two days of the calendars it has reminders in, and tells of each
 * occurrence at its time.
 */

#pragma once

#include "src/model/Events.h"
#include "src/ui/components/elements/Calendar/CalendarView.h"
#include "src/ui/components/elements/Calendar/EventDialog.h"
#include "src/utils/IcsImport.h"

#include <QDate>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>

class ChatPage;
class EventPanel;
class FormAnswersDialog;
class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class MessageController;
    class NotificationController;
    class ThreadController;
    class UiController;
    class VoiceController;

    /**
     * @class CalendarController
     * @brief Drives a calendar's views, its open event, writing events, answering them, and reminders.
     */
    class CalendarController : public QObject {
        Q_OBJECT
    public:
        CalendarController(ChatPage* page, UiController* uiController, MessageController* messageController,
                           network::SocketManager* socketManager, session::ClientSession* session,
                           NotificationController* notifications, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

        /** @brief Asks for a new event in calendar @p channelId, written in already: from a scheduling poll's best time. */
        void newEventIn(quint64 channelId, const QString& title, const QDateTime& start, const QDateTime& end);

        /** @brief What joins an event's call and what opens its discussion; both made after this. */
        void setVoice(VoiceController* voice);
        void setThreads(ThreadController* threads) { threads_ = threads; }

        /**
         * @brief Which server this is, for copies of its events in My calendar.
         * @param server Gives "serverId", "server" (its name) and "serverIcon" (small, still, base64); empty while on none.
         */
        void setServerInfo(std::function<QJsonObject()> server) { server_ = std::move(server); }

        /** @brief Shows an event of a calendar channel about to open (or open): its month, the occurrence open beside it. */
        void openEvent(const QString& channelId, const QString& eventId, qint64 occurrence);

    private:
        /** @brief An event as this client knows it: what the server says, its title opened. */
        struct Event {
            model::events::EventInfo info;
            QString title;
        };

        /** @brief The occurrence open, and what is known of it beyond the views. */
        struct Open {
            QString eventId;
            qint64 occurrence = 0;
            bool loaded = false;
            QString content;           ///< Sealed, as the server sent it.
            QStringList going;         ///< Ids, the first so many.
            int counts[3] = { 0, 0, 0 };
            QString mine;
            QJsonArray myAnswers;      ///< Written ones sealed.
            bool mayReadAnswers = false;
            int replies = -1;          ///< Its discussion's messages; -1 while it has none.
        };

        /** @return Whether a calendar is what is open. */
        bool calendarOpen() const;

        /** @brief What is open changed: the calendar, its bar, and its panel come or go. */
        void placeChanged();

        /** @brief The bar's navigator and tabs as the view stands. */
        void refreshBar();

        /** @brief Asks for the span the view shows. */
        void requestSpan();

        /** @brief One frame of MAGIC_EVENT_*. */
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief The events of the span shown, as the server sent them. */
        void showSpan(const QJsonObject& answer);

        /** @brief A change somebody made, as the server told everyone who sees the calendar. */
        void applyUpdate(const QJsonObject& update);

        /** @brief Draws the views again from what is known. */
        void refreshView();

        /** @brief Opens an occurrence in the panel; an empty id closes it. */
        void openOccurrence(const QString& eventId, qint64 occurrence);

        /** @brief The panel, as the open occurrence stands. */
        void refreshPanel();

        /** @brief Says whether this account is going: asking first what the event asks, if it asks. */
        void answer(const QString& status, bool askAgain);

        /** @brief Asks for a new event, on @p day (at @p time, when one is given); or for changes to the open one. */
        void newEvent(const QDate& day, const QTime& time = QTime());
        void editOpen();

        /** @brief Asks for a new event in @p channelId, as @p start has it. */
        void openNewEvent(const QString& channelId, const EventDialog::Values& start);

        /** @return The channels an event may be in. */
        EventDialog::Choices placeChoices() const;

        /** @brief Right-clicked on a day: New event, written in for that day (and hour). */
        void showDayMenu(const QDate& day, const QTime& time, const QPoint& at);

        /** @brief Right-clicked: Edit and Delete for an event this account may change; the event is opened first. */
        void showEventMenu(const QString& eventId, qint64 occurrence, const QPoint& at);

        /** @brief Cancels the open event, once that is confirmed. */
        void deleteOpen();

        /** @brief Everyone's answers to the open occurrence, for whoever may read them. */
        void readAnswers();

        /** @brief Saves the open event as a calendar file. */
        void exportOpen();

        /** @brief Copies the open event into My calendar, with where it came from; once its words are here. */
        void saveCopy(const QString& eventId);

        /** @brief Tells My calendar's copies of this calendar's events what it shows now. */
        void noteForCopies(qint64 fromMs, qint64 toMs);

        /** @brief Asks for a calendar file and reads it. */
        void importFile();

        /** @brief Reads the calendar file at @p path; its events are offered to be made here. */
        void importPath(const QString& path);

        /** @brief An answer to a look at the events already in the calendar, for those the file holds twice. */
        void probeAnswered(const QJsonObject& answer);

        /** @brief Shows what the file holds, with those already here unticked. */
        void showImport();

        /** @brief Makes the next ticked event; the one after it when this one is answered. */
        void importStep();

        /** @brief The server's answer to the event just sent. */
        void importAnswered(const QJsonObject& answer);

        /** @brief Ends the import: what was made, what was not, and why it stopped if it did. */
        void finishImport(const QString& stoppedBecause);

        /** @return An imported event as the event dialog writes one. */
        EventDialog::Values valuesOf(const utils::ics::Imported& e) const;

        /** @brief This device's reminder for the open event: picked from a menu at @p at. */
        void pickReminder(const QPoint& at);

        /** @brief Looks at the next two days of every calendar with a reminder in it. */
        void checkReminders();

        /** @brief checkReminders() soon: changes that come together are looked at once. */
        void checkRemindersSoon();

        /** @brief Sets a timer for each reminded occurrence in an answer from checkReminders(). */
        void scheduleReminders(const QJsonObject& answer);

        /** @return Minutes before an event this device reminds of it; -1 for none. */
        int reminderFor(const QString& eventId) const;

        /** @brief Remembers the reminder for an event in a calendar; -1 forgets it. */
        void setReminder(const QString& channelId, const QString& eventId, int minutes);

        /** @return Where this account's reminders on this server are kept; empty while that is not known. */
        QString remindersGroup() const;

        /** @brief Stops the timers of @p channelId, or of one event in it. */
        void dropTimers(const QString& channelId, const QString& eventId = QString());

        /** @return The words for a reminder: "Reminder 1 hour before", or "No reminder". */
        static QString reminderText(int minutes);

        /** @return The span shown, as instants: from its first day's start to after its last day. */
        QPair<qint64, qint64> spanMs() const;

        /** @return The span shown, as the bar's navigator says it: "October 2026", "12 – 18 October 2026". */
        QString spanText() const;

        /** @return An event's occurrence, as the views show it. */
        CalendarView::Occurrence occurrenceOf(const Event& e, qint64 start) const;

        /** @return "Saturday 17 October · 19:00–22:00" */
        QString whenText(const model::events::EventInfo& e, qint64 occurrence) const;

        /** @return @p plain sealed under @p channelId's key; empty when there is none. */
        QString seal(const QString& plain, const QString& channelId) const;
        /** @return @p sealed opened under @p channelId's key, the calendar shown's when empty. */
        QString unseal(const QString& sealed, const QString& channelId = QString()) const;
        QString nameOf(quint64 userId) const;
        void send(quint32 magic, const QJsonObject& request);

        /** @return The call an event happens in, "Lounge › Raid team"; empty when its place is no voice or streaming channel this account sees. */
        QString callPlaceOf(const model::events::EventInfo& e) const;

        /** @return Whether an occurrence from @p start to @p end may be joined at @p nowMs: from a little before it until it ends. */
        static bool joinOpen(qint64 start, qint64 end, qint64 nowMs);

        /** @brief Into the call an occurrence happens in: its room of a voice channel, or watching a streaming one. */
        void join(const QString& eventId, qint64 occurrence);

        /** @brief Opens the open event's discussion, started first if it has none. */
        void discuss();

        /** @brief The line over the calendar: the nearest occurrence in a call this account is going to, or none. */
        void refreshSoon(const QVector<CalendarView::Occurrence>& items);

        QPointer<ChatPage>      page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        NotificationController* notifications_;
        ui::IUserPrompts*       prompts_;

        EventPanel* panel_ = nullptr;
        VoiceController* voice_ = nullptr;
        ThreadController* threads_ = nullptr;
        QPointer<EventDialog> dialog_;   ///< The event being written, told of rooms as they become known.
        QTimer* tick_ = nullptr;         ///< Keeps the ways in and the line over the calendar up to the minute.

        /** @brief The calendar shown, how, and from which day. */
        QString channel_;
        CalendarView::Mode mode_ = CalendarView::Mode::Month;
        QDate anchor_;
        QHash<QString, int> modes_;
        QString asked_;                ///< The span last asked for, so a late answer is let go.

        /** @brief Its events, and per occurrence how many said what and what this account said. */
        QHash<QString, Event> events_;
        QHash<QString, QVector<int>> counts_;   ///< "eventId|occurrence" -> going, maybe, cant.
        QHash<QString, QString> mine_;          ///< "eventId|occurrence" -> status.

        Open open_;

        /** @brief An event to edit as soon as its words are here: asked for from the menu before they were. */
        QString editWhenLoaded_;
        QString saveWhenLoaded_;        ///< "Save to my calendar" chosen while the event was on its way.
        QString showChannel_;           ///< openEvent(): the channel, event and occurrence to show once its span is in.
        QString showEvent_;
        qint64  showOccurrence_ = 0;
        std::function<QJsonObject()> server_;

        /** @brief Everyone's answers, being read, and how far. */
        QPointer<FormAnswersDialog> answersDialog_;
        int answersOffset_ = 0;
        bool answersMore_ = false;

        /** @brief Reminders: a timer per occurrence ("channel|event|occurrence"), those told of, and calendars being looked at. */
        QHash<QString, QTimer*> timers_;
        QSet<QString> told_;
        QSet<QString> remindersAsked_;
        QTimer* checkTimer_ = nullptr;
        QTimer* checkSoon_ = nullptr;

        /** @brief A file being imported: read, looked at against the calendar, then made one event at a time. */
        struct Import {
            bool probing = false;               ///< Waiting for the events already in the calendar.
            bool running = false;               ///< Making events.
            bool waiting = false;               ///< An event is sent and not answered.
            QString channel;
            QString fileName;
            QString leftOut;                    ///< What the file held that is not offered, in words.
            QVector<utils::ics::Imported> events;
            QSet<QString> pending;              ///< Looks at the calendar still to be answered.
            QSet<QString> existing;             ///< "title|start" of the events already there.
            QVector<int> queue;                 ///< The events to make, as indexes into events.
            int next = 0;
            int done = 0;
            int failed = 0;
            int rateRetries = 0;                ///< In a row, for the event now being sent.
            QStringList failures;               ///< The first few that failed, with why.
            int colour = 1;                     ///< Every event is made in it: an index of model::lists::colourOf().
        };
        Import import_;
        QTimer* importTimer_ = nullptr;         ///< The pace between events, and how long the looks at the calendar are waited for.
    };

}
