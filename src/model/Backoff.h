/**
 * @file Backoff.h
 * @brief A wait that doubles with each failure in a row, within bounds.
 * @author SashexSRB
 */
#pragma once

#include <QtGlobal>

namespace synapsys::model {

    /** @brief Waits @c first after one failure, doubled per further one, at most @c longest; the unit is the caller's. */
    struct Backoff {
        qint64 first;
        qint64 longest;

        /** @return The wait after @p failures in a row; 0 before any. */
        constexpr qint64 after(int failures) const {
            if (failures <= 0) return 0;
            qint64 wait = first;
            for (int i = 1; i < failures && wait < longest; ++i) wait *= 2;
            return wait < longest ? wait : longest;
        }
    };

}
