/**
 * @file LineDiff.h
 * @brief What changed between two texts, line by line.
 * @author SashexSRB
 *
 * Myers' O(ND) difference algorithm in its linear-space form: the shortest
 * script of lines kept, taken away and added, found from both ends at once
 * and split at the middle, so a page's history compares in time that grows
 * with how much changed and memory that grows with how long it is. Lines are
 * numbered first, equal lines alike, so comparing two is comparing two ints.
 *
 * Past a bound on how much changed, the rest of a stretch is shown as taken
 * away and added whole: a wholly rewritten page answers at once, not late.
 */

#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace synapsys::utils::diff {

    /** @brief One line of the comparison. */
    struct Line {
        enum class Kind { Same, Removed, Added };

        Kind kind = Kind::Same;
        QString text;
    };

    /**
     * @brief Compares two texts line by line.
     * @param before The older text.
     * @param after The newer one.
     * @return Every line of both, in order: kept ones once, taken-away ones before what replaced them.
     */
    QVector<Line> lines(const QString& before, const QString& after);
}
