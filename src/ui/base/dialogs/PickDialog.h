/**
 * @file PickDialog.h
 * @brief A pop-up to pick from: what is picked, a search when asked, the rows in a scrolled column, the buttons.
 * @author SashexSRB
 */

#pragma once

#include "PopupDialog.h"

class QLineEdit;

namespace synapsys::ui {

    /** @brief The pick skeleton; the subclass makes its rows, filters them and adds its buttons. */
    class PickDialog : public PopupDialog {
        Q_OBJECT

    public:
        /** @brief Titled @p title over @p note (none when empty); a search field when @p searchPlaceholder is not empty. */
        PickDialog(const QString& objectName, const QString& title, const QString& note, const QString& searchPlaceholder,
                   QWidget* parent = nullptr);

    protected:
        /** @return The search field; null when there is none. */
        QLineEdit* search() const { return search_; }

        /** @return The widget rows are made in. */
        QWidget* rowParent();

        /** @brief Puts @p row at the end of the column. */
        void addRow(QWidget* row);

        /** @brief Takes every row away. */
        void clearRows();

        /** @brief Shows @p text over the rows; empty hides it. */
        void setEmptyText(const QString& text);

    private:
        /** @brief The scrolled column, made at the end of the pop-up the first time it is needed. */
        QVBoxLayout* rows();

        QLineEdit* search_ = nullptr;
        QVBoxLayout* rows_ = nullptr;
        QLabel* empty_ = nullptr;
    };
}
