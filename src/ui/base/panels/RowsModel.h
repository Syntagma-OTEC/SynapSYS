/**
 * @file RowsModel.h
 * @brief A list model holding its rows as values, for delegates that paint a row from the model alone.
 * @author SashexSRB
 */

#pragma once

#include "MessageRef.h"

#include <QAbstractListModel>
#include <QVector>

#include <type_traits>

namespace synapsys::ui {

    /** @brief Rows of @p T; a delegate reads its row with at(), the view only counts them. */
    template <class T>
    class RowsModel : public QAbstractListModel {
    public:
        using QAbstractListModel::QAbstractListModel;

        int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : int(rows_.size()); }

        QVariant data([[maybe_unused]] const QModelIndex& index, [[maybe_unused]] int role) const override {
            // A message row is read out; the delegate paints every row.
            if constexpr (std::is_base_of_v<MessageRef, T>)
                if (role == Qt::AccessibleTextRole && index.isValid()) return spoken(rows_.at(index.row()));
            return {};
        }

        /** @return Every row, in order. */
        const QVector<T>& rows() const { return rows_; }

        /** @return Row @p row; the caller keeps it in range. */
        const T& at(int row) const { return rows_.at(row); }

        /** @brief The rows anew. */
        void set(QVector<T> rows) {
            beginResetModel();
            rows_ = std::move(rows);
            endResetModel();
        }

        /** @brief @p change applied to every row in place, repainted, the scroll kept. */
        template <class F>
        void forEach(F change) {
            for (T& row : rows_) change(row);
            if (!rows_.isEmpty()) emit dataChanged(index(0), index(int(rows_.size()) - 1));
        }

        /** @brief More rows after the last. */
        void append(const QVector<T>& more) {
            if (more.isEmpty()) return;
            beginInsertRows(QModelIndex(), int(rows_.size()), int(rows_.size() + more.size()) - 1);
            rows_ += more;
            endInsertRows();
        }

    private:
        QVector<T> rows_;
    };
}
