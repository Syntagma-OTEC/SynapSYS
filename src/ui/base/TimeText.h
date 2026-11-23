/**
 * @file TimeText.h
 * @brief How long ago something was, and lengths of time, in the app's one wording.
 * @author SashexSRB
 */

#pragma once

#include <QCoreApplication>
#include <QString>

namespace synapsys::ui {

    /** @brief Ages and lengths of time, said the same way on every page. */
    class TimeText {
        Q_DECLARE_TR_FUNCTIONS(TimeText)

    public:
        /** @brief When @p ms (since the epoch) was: just now, minutes, hours today, yesterday, days this week, else the date. */
        static QString ago(qint64 ms);

        /** @brief @p seconds in words, in its largest whole unit, for sentences: "5 minutes", "1 day". */
        static QString length(qint64 seconds);

        /** @brief @p ms in short units, rounded up: "45 s", "5 min", "3 h" (under two days), "4 days". */
        static QString shortLength(qint64 ms);
    };
}
