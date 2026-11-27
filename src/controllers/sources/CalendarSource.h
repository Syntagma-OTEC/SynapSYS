/**
 * @file CalendarSource.h
 * @brief What the one calendar controller asks of a calendar: a channel's on a server, or My calendar on this device.
 * @author SashexSRB
 */

#pragma once

#include "src/ui/channels/calendar/CalendarView.h"
#include "src/ui/channels/calendar/EventDialog.h"
#include "src/ui/channels/calendar/EventPanel.h"

#include <QPair>

class QMenu;

namespace synapsys::controller {

    /** @brief A calendar's events and what may be done with them; plain, as both kinds are QObjects already, and calling its CalendarController back. */
    class CalendarSource {
    public:
        virtual ~CalendarSource() = default;

        /** @return Whether this calendar is the one shown. */
        virtual bool isShown() const = 0;

        /** @return Its occurrences between two instants, as the views draw them. */
        virtual QVector<CalendarView::Occurrence> occurrences(qint64 fromMs, qint64 toMs) const = 0;

        /** @brief The view or the span shown changed: a server's calendar asks for it, one on this device has it. */
        virtual void viewChanged(CalendarView::Mode, qint64, qint64) {}

        /** @brief @p eventId's @p occurrence was opened beside the calendar; empty for none. */
        virtual void opened(const QString&, qint64) {}

        /** @brief Fills the open event's panel; false while there is nothing new to show. */
        virtual bool fillPanel(const QString& eventId, qint64 occurrence, EventPanel::Data& d) const = 0;

        /** @return Whether a new event may be added now. */
        virtual bool mayCreate() const = 0;

        /** @brief The dialog for a new event, starting as @p start. */
        virtual void create(EventDialog::Values start) = 0;

        /** @return Whether this account may change or delete @p eventId. */
        virtual bool mayChange(const QString& eventId) const = 0;

        /** @brief @p eventId's dialog, to change it. */
        virtual void edit(const QString& eventId) = 0;

        /** @return The question before deleting @p eventId, its title and words; an empty title for no such event. */
        virtual QPair<QString, QString> deleteQuestion(const QString& eventId) const = 0;

        /** @brief Deletes @p eventId, asked already. */
        virtual void remove(const QString& eventId) = 0;

        /** @return @p eventId's reminder in minutes before; negative for none. */
        virtual int reminder(const QString& eventId) const = 0;

        /** @brief Sets @p eventId's reminder to @p minutes before; negative for none. */
        virtual void setReminder(const QString& eventId, int minutes) = 0;

        /** @return The reminders offered, in minutes before; -1 for none. */
        virtual QVector<int> reminderChoices() const = 0;

        /** @brief What @p eventId's menu has above Edit and Delete. */
        virtual void addMenuItems(const QString&, QMenu&) {}
    };
}
