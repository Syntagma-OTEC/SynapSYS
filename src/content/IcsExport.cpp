#include "IcsExport.h"

#include <QDateTime>
#include <QTimeZone>

#include <algorithm>

namespace synapsys::utils::ics {

namespace {
    namespace ev = synapsys::model::events;

    /** @return An instant in UTC: 20261017T170000Z. */
    QString utc(qint64 ms) {
        return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
    }

    /** @return A day where the event was made: 20261017. */
    QString day(qint64 ms, const QString& zone) {
        const QTimeZone tz = ev::isZone(zone) ? QTimeZone(zone.toUtf8()) : QTimeZone::systemTimeZone();
        return QDateTime::fromMSecsSinceEpoch(ms, tz).date().toString(QStringLiteral("yyyyMMdd"));
    }
}

QString escape(const QString& text) {
    QString out;
    out.reserve(text.size());
    for (const QChar c : text) {
        if (c == QLatin1Char('\\') || c == QLatin1Char(';') || c == QLatin1Char(',')) {
            out += QLatin1Char('\\');
            out += c;
        } else if (c == QLatin1Char('\n')) {
            out += QStringLiteral("\\n");
        } else if (c == QLatin1Char('\r') || c.category() == QChar::Other_Control) {
            // Nothing a calendar would take for part of a value.
        } else {
            out += c;
        }
    }
    return out;
}

QByteArray fold(const QString& line) {
    const QByteArray bytes = line.toUtf8();
    QByteArray out;
    int width = 0;

    for (int i = 0; i < bytes.size();) {
        // One whole character at a time: its lead byte and what follows it.
        int length = 1;
        const unsigned char lead = static_cast<unsigned char>(bytes[i]);
        if (lead >= 0xF0) length = 4;
        else if (lead >= 0xE0) length = 3;
        else if (lead >= 0xC0) length = 2;
        length = std::min<int>(length, int(bytes.size()) - i);

        if (width + length > 75) {
            out += "\r\n ";
            width = 1;
        }
        out += bytes.mid(i, length);
        width += length;
        i += length;
    }
    out += "\r\n";
    return out;
}

namespace {
    /** @brief One event's lines, BEGIN:VEVENT to END:VEVENT. */
    QByteArray eventLines(const Event& e) {
        QByteArray out;
        auto line = [&out](const QString& l) { out += fold(l); };

        line(QStringLiteral("BEGIN:VEVENT"));
        line(QStringLiteral("UID:") + escape(e.uid));
        line(QStringLiteral("DTSTAMP:") + utc(QDateTime::currentMSecsSinceEpoch()));

        if (e.allDay) {
            line(QStringLiteral("DTSTART;VALUE=DATE:") + day(e.startMs, e.zone));
            line(QStringLiteral("DTEND;VALUE=DATE:") + day(e.endMs, e.zone));
        } else {
            line(QStringLiteral("DTSTART:") + utc(e.startMs));
            line(QStringLiteral("DTEND:") + utc(e.endMs));
        }

        // How it comes round, until when.
        QString rule;
        switch (e.repeat) {
            case ev::Repeat::Daily:    rule = QStringLiteral("FREQ=DAILY"); break;
            case ev::Repeat::Weekly:   rule = QStringLiteral("FREQ=WEEKLY"); break;
            case ev::Repeat::Fortnightly: rule = QStringLiteral("FREQ=WEEKLY;INTERVAL=2"); break;
            case ev::Repeat::Monthly:  rule = QStringLiteral("FREQ=MONTHLY"); break;
            case ev::Repeat::Yearly:   rule = QStringLiteral("FREQ=YEARLY"); break;
            case ev::Repeat::NoRepeat:     break;
        }
        if (!rule.isEmpty()) {
            if (e.untilMs > 0) rule += QStringLiteral(";UNTIL=") + utc(e.untilMs);
            line(QStringLiteral("RRULE:") + rule);
        }

        line(QStringLiteral("SUMMARY:") + escape(e.title));
        if (!e.description.isEmpty()) line(QStringLiteral("DESCRIPTION:") + escape(e.description));
        if (!e.location.isEmpty()) line(QStringLiteral("LOCATION:") + escape(e.location));
        line(QStringLiteral("END:VEVENT"));
        return out;
    }
}

QByteArray write(const Event& e) {
    return write(QVector<Event>{ e });
}

QByteArray write(const QVector<Event>& events) {
    QByteArray out;
    out += fold(QStringLiteral("BEGIN:VCALENDAR"));
    out += fold(QStringLiteral("VERSION:2.0"));
    out += fold(QStringLiteral("PRODID:-//SynapSYS//Calendar//EN"));
    for (const Event& e : events) out += eventLines(e);
    out += fold(QStringLiteral("END:VCALENDAR"));
    return out;
}

}
