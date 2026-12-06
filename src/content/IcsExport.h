/**
 * @file IcsExport.h
 * @brief One event as a calendar file (RFC 5545), for another calendar to take.
 * @author SashexSRB
 *
 * Written only, never read: a file made here holds what this client already
 * shows, its words escaped and its lines folded as the format wants them.
 */

#pragma once

#include "src/model/Events.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace synapsys::utils::ics {

    /** @brief An event as the file has it. */
    struct Event {
        QString uid;            ///< Stable for the event, so importing it again updates it.
        QString title;
        QString description;
        QString location;
        qint64  startMs = 0;
        qint64  endMs = 0;
        bool    allDay = false;
        QString zone;           ///< Where its whole days and repeats are counted.
        synapsys::model::events::Repeat repeat = synapsys::model::events::Repeat::NoRepeat;
        qint64  untilMs = 0;
    };

    /** @return The calendar file holding @p event. */
    QByteArray write(const Event& event);

    /** @brief A calendar file of several events, each as write() writes one. */
    QByteArray write(const QVector<Event>& events);

    /** @return @p text escaped for a value: backslashes, commas, semicolons and line ends. */
    QString escape(const QString& text);

    /** @return @p line folded at 75 octets, continued lines starting with a space, never inside a character. */
    QByteArray fold(const QString& line);
}
