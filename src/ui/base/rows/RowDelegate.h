/**
 * @file RowDelegate.h
 * @brief A list row's ground: the chosen one marked as the open channel is, the one pointed at washed through the style.
 * @author SashexSRB
 */

#pragma once

#include "ChosenRow.h"

#include <QStyledItemDelegate>

namespace synapsys::ui {

    /** @brief Paints a row's ground, then hands the row to paintRow(); moves only while pointed at with reduce motion on. */
    class RowDelegate : public QStyledItemDelegate {
    public:
        /** @brief How the selected row shows: chosen (a list of places) or as the cursor of a pick list (washed). */
        enum class Selection { Chosen, Cursor };

        /** @brief A row ground showing the selected row as @p selection says. */
        explicit RowDelegate(QObject* parent = nullptr, Selection selection = Selection::Chosen)
            : QStyledItemDelegate(parent), selection_(selection) {}

        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    protected:
        /** @return Whether @p index is the chosen row; by default the selected one. */
        virtual bool chosenAt(const QStyleOptionViewItem& option, const QModelIndex& index) const;

        /** @return The edge the chosen row's accent runs down. */
        virtual ChosenEdge chosenEdge() const { return ChosenEdge::Left; }

        /** @brief Paints the row over its ground, the painter saved and smoothed. */
        virtual void paintRow(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const = 0;

    private:
        Selection selection_;
    };
}
