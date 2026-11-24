/**
 * @file PasswordConfirmDialog.h
 * @brief A pop-up that asks for the password before an action: what it does, its own parts, the field, the way on.
 * @author SashexSRB
 */

#pragma once

#include "PopupDialog.h"

namespace synapsys::ui {

    class SecretField;

    /** @brief Asks for the password; the subclass acts on it in submit() and answers with finish() or refuse(). */
    class PasswordConfirmDialog : public PopupDialog {
        Q_OBJECT

    public:
        /** @brief Titled @p title, saying @p text over the field named @p fieldLabel; @p destructive: red, Enter cancels. */
        PasswordConfirmDialog(const QString& objectName, const QString& title, const QString& text, const QString& fieldLabel,
                              const QString& confirm, bool destructive, QWidget* parent = nullptr);

        /** @brief What the password was for is done: the pop-up closes. */
        void finish();

        /** @brief It was not: @p text under the field, and the pop-up can be used again. */
        void refuse(const QString& text);

        /** @brief Greys the field and the buttons out while the answer is awaited. */
        void setBusy(bool busy) override;

        /** @return The password field. */
        SecretField* field() const { return field_; }

        /** @return The confirm button. */
        QPushButton* confirmButton() const { return confirm_; }

    protected:
        /** @brief Acts on @p password, taken at the confirm click with the pop-up busy. */
        virtual void submit(const QString& password) = 0;

        /** @return The column between the text and the field, for the pop-up's own parts. */
        QVBoxLayout* parts() const { return parts_; }

    private:
        /** @brief The confirm button while a password is typed and nothing is pending. */
        void refresh();

        QVBoxLayout* parts_ = nullptr;
        SecretField* field_ = nullptr;
        QPushButton* confirm_ = nullptr;
    };
}
