/**
 * @file PersonalCalendar.h
 * @brief My calendar: the device's own events, kept sealed beside its notes, never sent anywhere.
 *
 * One file for the whole device, sealed under the personal notes' key: it
 * opens and locks with them, and goes with their Delete all. Each change is
 * written a moment later, so a burst of them is one write. A file that does
 * not read is put aside, never overwritten, and the calendar starts empty.
 *
 * @author SashexSRB
 */

#pragma once

#include "src/model/Events.h"

#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

#include <optional>

class QTimer;

namespace synapsys::network {

    /**
     * @class PersonalCalendar
     * @brief The device's own events; one for the whole app.
     */
    class PersonalCalendar : public QObject {
        Q_OBJECT

    public:
        /** @brief Most events kept; one more is refused. */
        static constexpr int kMaxEvents = model::events::kMaxEvents;

        /** @brief The reminders an event may have, in minutes before it starts; -1 for none. */
        static constexpr int kReminders[] = { -1, 0, 15, 60, 1440 };

        /** @brief One event of My calendar. */
        struct Event {
            QString id;                  ///< 32 hex characters.
            QString title;               ///< One line, 1 to kMaxTitleChars.
            QString description;         ///< Up to kMaxDescriptionChars.
            QString place;               ///< Where, in words; one line.
            qint64  startMs = 0;
            qint64  endMs = 0;           ///< For one all day, the start of the day after its last.
            bool    allDay = false;
            model::events::Repeat repeat = model::events::Repeat::None;
            qint64  untilMs = 0;         ///< When its repeats end; 0 for never.
            QString zone;                ///< Where it repeats from; this device's when it was made.
            int     colour = 1;          ///< An index of model::lists::colourOf().
            int     reminder = 60;       ///< Minutes before; -1 for none.
            qint64  changedMs = 0;
            QJsonObject source;          ///< Where it came from: a server's event or a note; empty when made here.

            /** @return It as the occurrences of model::events count them. */
            model::events::EventInfo info() const;
        };

        /** @brief Why something was refused. */
        enum class Result { Ok, Locked, NoSuchEvent, Invalid, Full };

        /** @return The app's one. */
        static PersonalCalendar& instance();

        /** @return Where it is kept. */
        static QString path();

        /** @return Whether it is open: whether the notes are. */
        bool isOpen() const { return open_; }

        /** @return Every event, in no order; empty while locked. */
        const QVector<Event>& events() const { return events_; }
        const Event* event(const QString& id) const;

        /**
         * @return @p e as it may be kept: names one line, every text cut to fit, its times sane, its
         *         reminder one of kReminders; nothing when it cannot be kept at all.
         */
        static std::optional<Event> clean(Event e);

        /**
         * @return What an event keeps of where it came from: a server's event ("server": its server, channel,
         *         event, organiser, when it was saved, what it was then and any change seen since) or a note
         *         ("note": its notebook and note); names one line, ids as digits or hex, nothing else.
         */
        static QJsonObject cleanSource(const QJsonObject& source);

        /** @brief Removes every event saved from one server. @return How many went. */
        int removeFromServer(const QString& serverId);

        /** @return A server's event as a copy remembers it: its times, title and repeat. */
        static QJsonObject snapshotOf(const model::events::EventInfo& info, const QString& title);

        /** @return The copy of a server's event, if one was saved; null for none. */
        const Event* savedFrom(const QString& serverId, const QString& eventId) const;

        /** @brief A server's event as its calendar shows it now: its copy notes a change, or that there is none. */
        void noteServerEvent(const QString& serverId, const QString& eventId, const QJsonObject& snapshot);

        /** @brief A server's event deleted there: its copy says so. */
        void noteServerGone(const QString& serverId, const QString& eventId);

        /**
         * @brief A stretch of a server's calendar channel as it was shown: a copy of an event that would be in
         *        it, and is not, is of one deleted there.
         */
        void noteServerSpan(const QString& serverId, const QString& channelId, qint64 fromMs, qint64 toMs,
                            const QSet<QString>& eventIds);

        /**
         * @brief What was done with a change seen on the server: taken into the copy, or not.
         * @param take Update: the copy becomes as the server's is. Else Keep mine: the change is not asked about again.
         */
        Result resolveChange(const QString& id, bool take);

        /** @brief Adds an event. @param id Set to its new id on success. */
        Result add(const Event& e, QString* id = nullptr);

        /**
         * @brief Adds many at once, as an import does: one change, one write, however many.
         * @return How many were added; the rest did not clean or did not fit.
         */
        int addMany(const QVector<Event>& events);

        /** @brief Changes an event, found by its id. */
        Result update(const Event& e);

        /** @brief Deletes an event, for good. */
        Result remove(const QString& id);

        /** @brief Until when reminders were told of: one missed while the app was closed is told once at the next start. */
        qint64 remindedUntil() const { return remindedUntil_; }
        void setRemindedUntil(qint64 ms);

        /** @brief Writes what is waiting now, as before the app quits. */
        void flush();

    signals:
        /** @brief An event was added, changed or deleted, or the calendar was opened or locked. */
        void changed();

        /** @brief The calendar could not be written to disk; it stays in memory and is tried again. */
        void writeFailed();

    protected:
        explicit PersonalCalendar(QObject* parent = nullptr);

    private:
        void load();
        void unload();
        void saveSoon();

        bool open_ = false;
        QVector<Event> events_;
        qint64 remindedUntil_ = 0;
        QTimer* save_ = nullptr;
    };
}
