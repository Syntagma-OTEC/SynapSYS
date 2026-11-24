/**
 * @file ScrolledColumn.h
 * @brief A see-through scrolled column of rows, as dialogs that list their own rows use it.
 * @author SashexSRB
 */

#pragma once

class QScrollArea;
class QVBoxLayout;
class QWidget;

namespace synapsys::ui {

    /** @brief The scroll area and the column inside it, which ends in a stretch. */
    struct ScrolledColumn {
        QScrollArea* scroll = nullptr;
        QVBoxLayout* rows = nullptr;
    };

    /** @brief A column of rows @p spacing apart, @p rightMargin clear of the scroll bar, in a frameless vertical scroll. */
    ScrolledColumn scrolledColumn(QWidget* parent, int spacing, int rightMargin = 0);
}
