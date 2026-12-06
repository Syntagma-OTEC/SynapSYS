/**
 * @file IcsImport.h
 * @brief Events out of a calendar file (RFC 5545), for IcsExport's counterpart: read what a calendar made, take only what fits.
 * @author SashexSRB
 *
 * A file is anyone's: read() holds it to a size and a count, takes no more of a
 * line than an event can use, and never trusts a date or a rule it cannot place.
 * What a calendar here cannot keep (a rule with several days, an exception to a
 * rule) is left out and said so, never guessed at.
 */

#pragma once

#include "src/model/Events.h"

#include <QByteArray>
#include <QDate>
#include <QDateTime>
#include <QString>
#include <QVector>

namespace synapsys::utils::ics {

    /** @brief The largest file read, in bytes, and the most events taken from one. */
    inline constexpr qsizetype kMaxFileBytes = 1024 * 1024;
    inline constexpr int kMaxImported = 200;

    /** @brief What was left out of an event to make it fit; the bits of Imported::notes. */
    enum Note : unsigned {
        NoteRepeatDropped  = 1u << 0,  ///< Its repeat rule is one this calendar cannot keep: it comes once.
        NoteDatesLeftOut   = 1u << 1,  ///< Dates taken out of its repeats are not kept.
        NoteZoneUnknown    = 1u << 2,  ///< Its time zone is not one known here: its times are read in this device's.
        NoteTextCut        = 1u << 3,  ///< Its title, words or place were cut to fit.
        NoteNoEnd          = 1u << 4,  ///< It had no end: it lasts an hour (a day, when it is all day).
    };

    /** @brief One event as it would be made here, in the terms the event dialog uses. */
    struct Imported {
        QString title;                ///< Empty when the file gave none: the one who imports names it.
        QString description;
        QString location;
        QDateTime start;              ///< In this device's time; for one all day, midnight of its first day.
        QDateTime end;                ///< For one all day, midnight of the day after its last.
        bool allDay = false;
        synapsys::model::events::Repeat repeat = synapsys::model::events::Repeat::NoRepeat;
        QDate until;                  ///< Its last day; invalid for no end.
        QString zone;                 ///< Where its repeats are counted, when the file said and it is known; else empty.
        unsigned notes = 0;           ///< Note bits.
    };

    /** @brief What a file held. */
    struct Parsed {
        enum class Problem { None, TooLarge, NotACalendar };

        Problem problem = Problem::None;
        QVector<Imported> events;     ///< At most kMaxImported, in the file's order.
        int cancelled = 0;            ///< Left out: marked cancelled.
        int changedOccurrences = 0;   ///< Left out: one occurrence of a repeating event, changed.
        int invalid = 0;              ///< Left out: no start, a date that is none, out of range, or longer than a fortnight.
        int beyondLimit = 0;          ///< Left out: past kMaxImported.
    };

    /** @return What @p file holds; nothing in it when it is none. */
    /** @brief How much a reader takes, and what it keeps: a server's calendar's, or more for My calendar. */
    struct Options {
        qsizetype maxBytes = kMaxFileBytes;
        int       maxEvents = kMaxImported;
        bool      yearly = false;     ///< Keep "every year": My calendar has it, no server does.
    };

    Parsed read(const QByteArray& file, const Options& options = {});

    /** @return @p text as a value was written: \n, \, \; and \\ undone. */
    QString unescape(const QString& text);

}
