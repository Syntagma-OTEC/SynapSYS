/**
 * @file AddServerDialog.h
 * @brief Small dialog for adding a new saved server entry.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QCoreApplication>

#include "src/network/ServerAddress.h"
#include "src/ui/base/PlainText.h"

namespace synapsys::ui {
    /**
     * @class AddServerDialog
     * @brief Asks for a server's address before it is probed and saved.
     *
     * One field: a name or an IP address, with or without a port. Without
     * one, the server's DNS record or the default port is used each time it
     * is connected to.
     */
    class AddServerDialog : public QDialog {
        Q_OBJECT
    public:
        /**
         * @brief Builds the dialog with its address field.
         * @param parent Parent widget.
         */
        explicit AddServerDialog(QWidget* parent = nullptr) : QDialog(parent) {
            setWindowTitle(QCoreApplication::translate("AddServerDialog", "dialog.addServer.title"));
            setMinimumWidth(340);

            addressEdit = new QLineEdit(this);
            addressEdit->setMaxLength(network::ServerAddress::kMaxChars);
            addressEdit->setPlaceholderText(QCoreApplication::translate("AddServerDialog", "placeholder.address"));

            auto* hint = plainLabel(new QLabel(QCoreApplication::translate("AddServerDialog", "hint.address"), this));
            hint->setObjectName("fieldHint");
            hint->setWordWrap(true);

            errorLabel = plainLabel(new QLabel(QCoreApplication::translate("AddServerDialog", "error.invalidAddress"), this));
            errorLabel->setObjectName("fieldError");
            errorLabel->setWordWrap(true);
            errorLabel->hide();

            // Typing again is fixing it; the error goes until the next try.
            connect(addressEdit, &QLineEdit::textEdited, errorLabel, &QWidget::hide);

            auto* form = new QFormLayout;
            form->addRow(QCoreApplication::translate("AddServerDialog", "label.address"), addressEdit);

            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
            connect(buttons, &QDialogButtonBox::accepted, this, &AddServerDialog::acceptIfValid);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

            auto* layout = new QVBoxLayout(this);
            layout->addLayout(form);
            layout->addWidget(hint);
            layout->addWidget(errorLabel);
            layout->addWidget(buttons);
        }

        /**
         * @brief The address the user entered, once the dialog was accepted.
         * @return The host, and the port or 0 for automatic.
         */
        network::ServerAddress address() const { return address_; }

    private:
        /** @brief Closes the dialog only on an address that reads as one. */
        void acceptIfValid() {
            const auto parsed = network::ServerAddress::parse(addressEdit->text());
            if (!parsed) {
                errorLabel->show();
                addressEdit->setFocus();
                return;
            }

            address_ = *parsed;
            accept();
        }

        /** @brief Input for the address. */
        QLineEdit* addressEdit;

        /** @brief Says the address is not one. */
        QLabel* errorLabel;

        /** @brief What was accepted. */
        network::ServerAddress address_;
    };
}
