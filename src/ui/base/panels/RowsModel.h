/**
 * @file RowsModel.h
 * @brief A list model holding its rows as values, for delegates that paint a row from the model alone.
 * @author SashexSRB
 */

#pragma once

#include <QAbstractListModel>
#include <QVector>

namespace synapsys::ui {

    /** @brief Rows of @p T; a delegate reads its row with at(), the view only counts them. */
    template <class T>
    class RowsModel : public QAbstractListModel {
    public:
        using QAbstractListModel::QAbstractListModel;

        int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : int(rows_.size()); }

        QVariant data(const QModelIndex&, int) const override { return {}; }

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
