/**
 * @file FilterProxyModel.h
 * @brief A sort/filter proxy whose filter changes the same way on every Qt 6.
 * @author SashexSRB
 */

#pragma once

#include <QSortFilterProxyModel>
#include <QtGlobal>

#include <utility>

/** @brief QSortFilterProxyModel with one way to change a row filter. */
class FilterProxyModel : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    /** @brief Changes what the row filter accepts. */
    template <typename Change>
    void changeRowFilter(Change&& change) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
        beginFilterChange();
        std::forward<Change>(change)();
        endFilterChange(Direction::Rows);
#elif QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        beginFilterChange();
        std::forward<Change>(change)();
        invalidateRowsFilter();
#else
        std::forward<Change>(change)();
        invalidateRowsFilter();
#endif
    }
};
