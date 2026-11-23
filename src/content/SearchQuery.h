/**
 * @file SearchQuery.h
 * @brief A search as typed: its words, and the filters that narrow it.
 * @author SashexSRB
 *
 * Filters are written into the query as key:value, the value in quotes when
 * it has spaces in it:
 *
 *   from:name      written by that member      mentions:name  mentioning them
 *   in:channel     in that channel             has:link|image|file|video
 *   pinned:yes|no  pinned or not               before:/after:/during:date
 *
 * The same filter twice means either: from:a from:b is what a or b wrote.
 * Names are matched without regard to case, a whole name first and then the
 * start of one, if only one member's starts so. Dates are year-month-day or
 * as this language writes them, and mean the whole local day.
 *
 * Whatever is not a filter is the words to look for.
 */

#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

namespace synapsys::utils {

    /** @brief A search, taken apart. */
    struct SearchQuery {
        QString           text;       ///< The words, quotes and all.
        QVector<quint64>  authorIds;  ///< from:
        QVector<quint64>  mentionIds; ///< mentions:
        QStringList       channelIds; ///< in:
        quint8            has = 0;    ///< has:, as search::Has bits.
        std::optional<bool>   pinned; ///< pinned:
        std::optional<qint64> afterMs;  ///< after: or during:, the moment the earliest may follow.
        std::optional<qint64> beforeMs; ///< before: or during:, the moment the latest must precede.
        QStringList       problems;   ///< Filters that name nobody or nothing, as typed.

        /** @return Whether there is anything to look for: words, or a filter. */
        bool isEmpty() const;
    };

    /** @brief What names in a query are looked up against. */
    struct SearchNames {
        /** @brief Every member that may be named, as id and name. */
        QVector<QPair<quint64, QString>> members;
        /** @brief Every channel that may be named, as id and name; empty in a conversation. */
        QVector<QPair<QString, QString>> channels;
    };

    /** @brief The filter keys, as they are typed. */
    QStringList searchFilterKeys();

    /**
     * @brief Takes a query apart.
     * @param input What was typed.
     * @param names Who and what its filters may name.
     */
    SearchQuery parseSearchQuery(const QString& input, const SearchNames& names);

    /** @brief The filter the cursor is in, for suggesting how to finish it. */
    struct TypedFilter {
        QString key;    ///< Without the colon, lower case; empty while only the start of a key is typed.
        QString value;  ///< What follows the colon so far, without an opening quote.
        int     start = 0; ///< Where the filter starts in the input.
        int     end = 0;   ///< Where it ends.
    };

    /**
     * @brief The word or filter being typed at @p cursor.
     * @return Nothing when the cursor is in plain words that cannot be the start of a key.
     */
    std::optional<TypedFilter> typedFilterAt(const QString& input, int cursor);

    /**
     * @brief The input with the filter at @p at completed as key:value, followed by a space.
     * @param newCursor Set to just after it.
     */
    QString completeTypedFilter(const QString& input, const TypedFilter& at, const QString& key, const QString& value,
                                int* newCursor);
}
