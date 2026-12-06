#include "IcsImport.h"

#include "TextSanitize.h"

#include <QHash>
#include <QStringList>
#include <QTimeZone>

#include <algorithm>

namespace synapsys::utils::ics {

namespace {
    namespace ev = synapsys::model::events;

    /** @brief The most events looked at in one file, listed or not. */
    constexpr int kMaxScanned = 2000;

    /** @brief The years a date may lie in: the server holds none outside these. */
    constexpr int kFirstYear = 1970;
    constexpr int kLastYear = 2100;

    /** @brief One line of the file: NAME;PARAM=value:VALUE. */
    struct Property {
        QString name;                      ///< Upper case.
        QHash<QString, QString> params;    ///< Names upper case, quotes taken off.
        QString value;
    };

    bool isNameChar(QChar c) {
        return (c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
            || (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || c == QLatin1Char('-');
    }

    /** @return The line split into its parts; false when it is not a property. */
    bool parseLine(const QString& line, Property* out) {
        qsizetype i = 0;
        while (i < line.size() && isNameChar(line[i])) ++i;
        if (i == 0 || i >= line.size() || (line[i] != QLatin1Char(';') && line[i] != QLatin1Char(':'))) return false;

        out->name = line.left(i).toUpper();
        out->params.clear();

        // Parameters: NAME=value, a value in quotes may hold ; and :.
        while (i < line.size() && line[i] == QLatin1Char(';')) {
            ++i;
            qsizetype nameStart = i;
            while (i < line.size() && isNameChar(line[i])) ++i;
            const QString paramName = line.mid(nameStart, i - nameStart).toUpper();
            if (i >= line.size() || line[i] != QLatin1Char('=')) return false;
            ++i;

            QString value;
            bool quoted = false;
            while (i < line.size()) {
                const QChar c = line[i];
                if (c == QLatin1Char('"')) quoted = !quoted;
                else if (!quoted && (c == QLatin1Char(';') || c == QLatin1Char(':'))) break;
                else value += c;
                ++i;
            }
            if (!paramName.isEmpty()) out->params.insert(paramName, value);
        }

        if (i >= line.size() || line[i] != QLatin1Char(':')) return false;
        out->value = line.mid(i + 1);
        return true;
    }

    /** @brief Most lines a file is read to: far past any real calendar of the largest size taken. */
    constexpr qsizetype kMaxLines = 200000;

    /** @return The lines of the file with those it folded joined again; blank ones, which say nothing, left out. */
    QStringList unfold(const QString& text) {
        QStringList lines;
        qsizetype start = 0;
        while (start <= text.size() && lines.size() < kMaxLines) {
            qsizetype end = text.indexOf(QLatin1Char('\n'), start);
            if (end < 0) end = text.size();

            QString line = text.mid(start, end - start);
            if (line.endsWith(QLatin1Char('\r'))) line.chop(1);
            if (line.isEmpty()) {
                start = end + 1;
                continue;
            }

            // A line that starts with a space or a tab goes on the one before it.
            if (!lines.isEmpty() && !line.isEmpty() && (line[0] == QLatin1Char(' ') || line[0] == QLatin1Char('\t')))
                lines.last() += line.mid(1);
            else
                lines.append(line);

            start = end + 1;
        }
        return lines;
    }

    /** @return Whether @p s is @p count digits and nothing else. */
    bool digits(const QString& s, qsizetype from, qsizetype count) {
        if (from + count > s.size()) return false;
        for (qsizetype i = from; i < from + count; ++i)
            if (s[i] < QLatin1Char('0') || s[i] > QLatin1Char('9')) return false;
        return true;
    }

    /** @brief A date, or a date and a time, as the file wrote it. */
    struct When {
        QDate date;
        QTime time;
        bool hasTime = false;
        bool utc = false;
        QString tzid;
        bool valid = false;
    };

    When parseWhen(const Property& p) {
        When w;
        const QString v = p.value.trimmed();
        if (!digits(v, 0, 8)) return w;

        w.date = QDate(v.mid(0, 4).toInt(), v.mid(4, 2).toInt(), v.mid(6, 2).toInt());
        if (!w.date.isValid() || w.date.year() < kFirstYear || w.date.year() >= kLastYear) return w;

        if (v.size() == 8) {
            w.valid = true;
            return w;
        }

        // YYYYMMDDTHHMMSS, with a Z for UTC.
        if (v[8] != QLatin1Char('T') || !digits(v, 9, 6) || (v.size() != 15 && !(v.size() == 16 && v[15] == QLatin1Char('Z')))) return w;
        w.time = QTime(v.mid(9, 2).toInt(), v.mid(11, 2).toInt(), v.mid(13, 2).toInt());
        if (!w.time.isValid()) return w;

        w.hasTime = true;
        w.utc = v.size() == 16;
        w.tzid = p.params.value(QStringLiteral("TZID")).trimmed();
        w.valid = true;
        return w;
    }

    /** @return The time zone a name stands for, if this device knows it; invalid otherwise. */
    QTimeZone zoneNamed(const QString& name) {
        if (name.isEmpty() || name.size() > ev::kMaxZoneChars) return QTimeZone();
        if (ev::isZone(name)) return QTimeZone(name.toUtf8());

        // A Windows name, as some programs write them.
        const QByteArray iana = QTimeZone::windowsIdToDefaultIanaId(name.toUtf8());
        return iana.isEmpty() ? QTimeZone() : QTimeZone(iana);
    }

    /** @return The instant a timed value stands for; invalid when the zone has no such moment. */
    QDateTime instantOf(const When& w, const QTimeZone& zone) {
        if (w.utc) return QDateTime(w.date, w.time, QTimeZone::UTC);
        if (zone.isValid()) return QDateTime(w.date, w.time, zone);
        return QDateTime(w.date, w.time);
    }

    /** @return The length a DURATION says, in seconds; -1 when it is none or too long. */
    qint64 durationSeconds(const QString& value) {
        QString v = value.trimmed();
        if (v.startsWith(QLatin1Char('+'))) v.remove(0, 1);
        if (!v.startsWith(QLatin1Char('P'))) return -1;

        qint64 total = 0;
        qint64 number = 0;
        bool haveNumber = false, inTime = false, any = false;
        for (qsizetype i = 1; i < v.size(); ++i) {
            const QChar c = v[i];
            if (c >= QLatin1Char('0') && c <= QLatin1Char('9')) {
                number = number * 10 + (c.unicode() - '0');
                haveNumber = true;

                // Far past anything an event may last: stop before the sum can overflow.
                if (number > 100000) return -1;
                continue;
            }
            if (c == QLatin1Char('T')) { inTime = true; continue; }
            if (!haveNumber) return -1;

            switch (c.unicode()) {
                case 'W': total += number * 7 * 86400; break;
                case 'D': total += number * 86400; break;
                case 'H': if (!inTime) return -1; total += number * 3600; break;
                case 'M': if (!inTime) return -1; total += number * 60; break;
                case 'S': if (!inTime) return -1; total += number; break;
                default: return -1;
            }
            number = 0;
            haveNumber = false;
            any = true;
        }
        return any && !haveNumber ? total : -1;
    }

    /** @brief A repeat rule's parts. */
    struct Rule {
        QString freq;
        int interval = 1;
        QString untilText;
        int count = 0;
        QStringList byDay;
        QString byMonthDay;
        QString byMonth;
        bool other = false;   ///< A part this calendar cannot honour.
    };

    Rule parseRule(const QString& value) {
        Rule r;
        for (const QString& part : value.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
            const qsizetype eq = part.indexOf(QLatin1Char('='));
            if (eq <= 0) { r.other = true; continue; }

            const QString key = part.left(eq).trimmed().toUpper();
            const QString v = part.mid(eq + 1).trimmed();
            if (key == QLatin1String("FREQ")) r.freq = v.toUpper();
            else if (key == QLatin1String("INTERVAL")) {
                bool ok = false;
                const int n = v.toInt(&ok);
                if (!ok || n < 1 || n > 1000) r.other = true;
                else r.interval = n;
            } else if (key == QLatin1String("UNTIL")) r.untilText = v;
            else if (key == QLatin1String("COUNT")) {
                bool ok = false;
                const int n = v.toInt(&ok);
                if (!ok || n < 1 || n > 100000) r.other = true;
                else r.count = n;
            } else if (key == QLatin1String("BYDAY")) r.byDay = v.toUpper().split(QLatin1Char(','), Qt::SkipEmptyParts);
            else if (key == QLatin1String("BYMONTHDAY")) r.byMonthDay = v;
            else if (key == QLatin1String("BYMONTH")) r.byMonth = v;
            else if (key == QLatin1String("WKST")) {
                // Which day a week starts on changes nothing here.
            } else r.other = true;
        }
        return r;
    }

    /** @return The two letters a day of the week goes by in a rule. */
    QString dayCode(const QDate& date) {
        static const char* const codes[] = { "MO", "TU", "WE", "TH", "FR", "SA", "SU" };
        return QString::fromLatin1(codes[date.dayOfWeek() - 1]);
    }

    /** @brief What a rule comes to here: how often, until when, and whether any of it is lost. */
    struct Repeating {
        ev::Repeat repeat = ev::Repeat::NoRepeat;
        QDate until;
        bool dropped = false;
    };

    Repeating repeatFor(const Rule& rule, const QDate& first, const QTimeZone& zone, bool yearly) {
        Repeating out;

        // Only the plain ones: every day, week, two weeks or month, on the day it starts.
        ev::Repeat repeat = ev::Repeat::NoRepeat;
        if (rule.freq == QLatin1String("DAILY") && rule.interval == 1 && rule.byDay.isEmpty() && rule.byMonthDay.isEmpty()) repeat = ev::Repeat::Daily;
        else if (rule.freq == QLatin1String("WEEKLY") && (rule.interval == 1 || rule.interval == 2) && rule.byMonthDay.isEmpty()
                 && (rule.byDay.isEmpty() || (rule.byDay.size() == 1 && rule.byDay.first() == dayCode(first))))
            repeat = rule.interval == 2 ? ev::Repeat::Fortnightly : ev::Repeat::Weekly;
        else if (rule.freq == QLatin1String("MONTHLY") && rule.interval == 1 && rule.byDay.isEmpty()
                 && (rule.byMonthDay.isEmpty() || rule.byMonthDay == QString::number(first.day())))
            repeat = ev::Repeat::Monthly;
        else if (yearly && rule.freq == QLatin1String("YEARLY") && rule.interval == 1 && rule.byDay.isEmpty()
                 && (rule.byMonthDay.isEmpty() || rule.byMonthDay == QString::number(first.day()))
                 && (rule.byMonth.isEmpty() || rule.byMonth == QString::number(first.month())))
            repeat = ev::Repeat::Yearly;

        // A month named, only for every year: anything else with one is not honoured here.
        if (!rule.byMonth.isEmpty() && repeat != ev::Repeat::Yearly) repeat = ev::Repeat::NoRepeat;

        if (rule.other || repeat == ev::Repeat::NoRepeat) {
            out.dropped = true;
            return out;
        }
        out.repeat = repeat;

        // Until a day, or for so many times: the day of the last.
        QDate last;
        if (!rule.untilText.isEmpty()) {
            When w;
            Property p;
            p.value = rule.untilText;
            w = parseWhen(p);
            if (!w.valid) {
                out.dropped = true;
                out.repeat = ev::Repeat::NoRepeat;
                return out;
            }
            last = w.date;
            if (w.hasTime && w.utc) last = QDateTime(w.date, w.time, QTimeZone::UTC).toTimeZone(zone.isValid() ? zone : QTimeZone::systemTimeZone()).date();
        } else if (rule.count > 0) {
            const qint64 n = rule.count - 1;
            switch (repeat) {
                case ev::Repeat::Daily:    last = first.addDays(n); break;
                case ev::Repeat::Weekly:   last = first.addDays(n * 7); break;
                case ev::Repeat::Fortnightly: last = first.addDays(n * 14); break;
                case ev::Repeat::Monthly:  last = first.addMonths(static_cast<int>(std::min<qint64>(n, 12000))); break;
                case ev::Repeat::Yearly:   last = first.addYears(static_cast<int>(std::min<qint64>(n, 1000))); break;
                case ev::Repeat::NoRepeat:     break;
            }
        }

        // One that ends before it starts, or after the years kept, ends nowhere.
        if (last.isValid() && last >= first && last.year() < kLastYear) out.until = last;
        return out;
    }

    /** @brief What an event of the file holds, before it is made into one. */
    struct Fields {
        QString summary, description, location;
        Property start, end;
        bool haveStart = false, haveEnd = false;
        QString duration, rule;
        bool cancelled = false, changed = false, datesLeftOut = false;
    };

    /** @return The event, or nothing when it is invalid; @p invalid counts why not. */
    bool build(const Fields& f, Imported* out, bool yearly) {
        if (!f.haveStart) return false;

        const When start = parseWhen(f.start);
        if (!start.valid) return false;

        Imported e;
        e.allDay = !start.hasTime;

        // Its own zone, when the file names one that is known; else this device's.
        QTimeZone zone;
        if (start.hasTime && !start.utc && !start.tzid.isEmpty()) {
            zone = zoneNamed(start.tzid);
            if (!zone.isValid()) e.notes |= NoteZoneUnknown;
        }

        QDateTime first, last;
        if (e.allDay) {
            first = QDateTime(start.date, QTime(0, 0));
            last = first.addDays(1);

            if (f.haveEnd) {
                const When end = parseWhen(f.end);
                if (!end.valid) return false;
                if (end.date > start.date) last = QDateTime(end.date, QTime(0, 0));
            } else if (!f.duration.isEmpty()) {
                const qint64 seconds = durationSeconds(f.duration);
                if (seconds < 0) return false;
                last = first.addDays(std::max<qint64>(1, (seconds + 86399) / 86400));
            } else {
                e.notes |= NoteNoEnd;
            }
        } else {
            first = instantOf(start, zone);
            if (!first.isValid()) return false;

            last = first.addSecs(3600);
            if (f.haveEnd) {
                const When end = parseWhen(f.end);
                if (!end.valid || !end.hasTime) return false;

                const QDateTime at = instantOf(end, end.tzid.isEmpty() ? zone : zoneNamed(end.tzid));
                if (!at.isValid() || at < first) return false;
                last = at;
            } else if (!f.duration.isEmpty()) {
                const qint64 seconds = durationSeconds(f.duration);
                if (seconds < 0) return false;
                last = first.addSecs(seconds);
            } else {
                e.notes |= NoteNoEnd;
            }
        }

        // Longer than a calendar here holds is not an event of it; whole days with a day to spare for the clocks.
        if (e.allDay ? first.daysTo(last) > 13 : first.msecsTo(last) > ev::kMaxDurationMs) return false;

        e.start = e.allDay ? first : first.toLocalTime();
        e.end = e.allDay ? last : last.toLocalTime();

        // Its words, as long as an event may hold.
        e.title = synapsys::text::displayName(f.summary, ev::kMaxTitleChars);
        e.description = synapsys::text::withoutControlsKeepingLines(f.description, ev::kMaxDescriptionChars);
        e.location = synapsys::text::displayName(f.location, ev::kMaxPlaceChars);
        if (synapsys::text::displayName(f.summary, 100000).size() > e.title.size()
            || synapsys::text::withoutControlsKeepingLines(f.description, 1000000).size() > e.description.size()
            || synapsys::text::displayName(f.location, 100000).size() > e.location.size())
            e.notes |= NoteTextCut;

        if (!f.rule.isEmpty()) {
            const Repeating r = repeatFor(parseRule(f.rule), start.date, zone, yearly);
            e.repeat = r.repeat;
            e.until = r.until;
            if (r.dropped) e.notes |= NoteRepeatDropped;
            if (r.repeat != ev::Repeat::NoRepeat && f.datesLeftOut) e.notes |= NoteDatesLeftOut;
            if (r.repeat != ev::Repeat::NoRepeat && zone.isValid() && !e.allDay) e.zone = QString::fromUtf8(zone.id());
        }

        *out = e;
        return true;
    }
}

QString unescape(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] == QLatin1Char('\\') && i + 1 < text.size()) {
            const QChar next = text[++i];
            out += (next == QLatin1Char('n') || next == QLatin1Char('N')) ? QLatin1Char('\n') : next;
        } else {
            out += text[i];
        }
    }
    return out;
}

Parsed read(const QByteArray& file, const Options& options) {
    Parsed result;
    if (file.size() > options.maxBytes) {
        result.problem = Parsed::Problem::TooLarge;
        return result;
    }

    QString text = QString::fromUtf8(file);
    if (text.startsWith(QChar(0xFEFF))) text.remove(0, 1);

    const QStringList lines = unfold(text);

    // Only a calendar: its first line says so.
    qsizetype first = 0;
    while (first < lines.size() && lines[first].trimmed().isEmpty()) ++first;
    if (first >= lines.size() || lines[first].trimmed().compare(QLatin1String("BEGIN:VCALENDAR"), Qt::CaseInsensitive) != 0) {
        result.problem = Parsed::Problem::NotACalendar;
        return result;
    }

    Fields fields;
    bool inEvent = false;
    int depth = 0;        ///< Components inside the event (an alarm): what they hold is not the event's.
    int scanned = 0;

    const int mostScanned = std::max(kMaxScanned, options.maxEvents * 2);
    for (qsizetype i = first; i < lines.size() && scanned < mostScanned; ++i) {
        Property p;
        if (!parseLine(lines[i], &p)) continue;

        if (p.name == QLatin1String("BEGIN")) {
            const QString what = p.value.trimmed().toUpper();
            if (!inEvent && what == QLatin1String("VEVENT")) {
                inEvent = true;
                depth = 0;
                fields = Fields();
            } else if (inEvent) {
                ++depth;
            }
            continue;
        }

        if (p.name == QLatin1String("END")) {
            if (inEvent && depth > 0) {
                --depth;
            } else if (inEvent && p.value.trimmed().compare(QLatin1String("VEVENT"), Qt::CaseInsensitive) == 0) {
                inEvent = false;
                ++scanned;

                Imported e;
                if (fields.cancelled) ++result.cancelled;
                else if (fields.changed) ++result.changedOccurrences;
                else if (!build(fields, &e, options.yearly)) ++result.invalid;
                else if (result.events.size() >= options.maxEvents) ++result.beyondLimit;
                else result.events.append(e);
            }
            continue;
        }

        if (!inEvent || depth > 0) continue;

        if (p.name == QLatin1String("SUMMARY")) fields.summary = unescape(p.value);
        else if (p.name == QLatin1String("DESCRIPTION")) fields.description = unescape(p.value);
        else if (p.name == QLatin1String("LOCATION")) fields.location = unescape(p.value);
        else if (p.name == QLatin1String("DTSTART")) { fields.start = p; fields.haveStart = true; }
        else if (p.name == QLatin1String("DTEND")) { fields.end = p; fields.haveEnd = true; }
        else if (p.name == QLatin1String("DURATION")) fields.duration = p.value;
        else if (p.name == QLatin1String("RRULE")) fields.rule = p.value;
        else if (p.name == QLatin1String("EXDATE") || p.name == QLatin1String("RDATE")) fields.datesLeftOut = true;
        else if (p.name == QLatin1String("RECURRENCE-ID")) fields.changed = true;
        else if (p.name == QLatin1String("STATUS") && p.value.trimmed().compare(QLatin1String("CANCELLED"), Qt::CaseInsensitive) == 0)
            fields.cancelled = true;
    }
    return result;
}

}
