/**
 * @file FilterProxyModel.h
 * @brief A sort/filter proxy whose filter changes the same way on every Qt 6.
 * @author SashexSRB
 *
 * How a proxy is told its filter changed moved twice: Qt 6.9 added
 * beginFilterChange(), to be called before the state changes, and Qt 6.10
 * added endFilterChange() to close it, deprecating invalidateFilter() for
 * 6.13. Before 6.9 there was only invalidateFilter(), called after. The
 * proxies here change their filter through changeRowFilter(), which does
 * whichever the Qt being built against has.
 */

#pragma once

#include <QSortFilterProxyModel>
#include <QtGlobal>

#include <utility>

/**
 * @class FilterProxyModel
 * @brief QSortFilterProxyModel with one way to change a row filter.
 */
class FilterProxyModel : public QSortFilterProxyModel {
public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    /**
     * @brief Changes what the row filter accepts.
     * @param change Applies the new filter state; called between whatever
     *        calls this Qt wants around it.
     */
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
