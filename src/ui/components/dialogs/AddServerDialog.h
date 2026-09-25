/**
 * @file AddServerDialog.h
 * @brief Small dialog for adding a new saved server entry.
 * @author SashexSRB
 */

#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QCoreApplication>

namespace synapsys::ui {
    /**
     * @class AddServerDialog
     * @brief Asks for a host and port before a server is probed and saved.
     */
    class AddServerDialog : public QDialog {
        Q_OBJECT
    public:
        /**
         * @brief Builds the dialog with its two fields.
         * @param parent Parent widget.
         */
        explicit AddServerDialog(QWidget* parent = nullptr) : QDialog(parent) {
            setWindowTitle(QCoreApplication::translate("AddServerDialog", "dialog.addServer.title"));
            setMinimumWidth(300);

            hostEdit = new QLineEdit(this);
            portSpin = new QSpinBox(this);
            portSpin->setRange(1,65536);
            portSpin->setValue(1644);

            auto* form = new QFormLayout;
            form->addRow(QCoreApplication::translate("AddServerDialog", "label.host"), hostEdit);
            form->addRow(QCoreApplication::translate("AddServerDialog", "label.port"), portSpin);

            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
            connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

            auto* layout = new QVBoxLayout(this);
            layout->addLayout(form);
            layout->addWidget(buttons);
        }

        /**
         * @brief The host the user entered.
         * @return The text, trimmed.
         */
        QString host() const { return hostEdit->text().trimmed(); }

        /**
         * @brief The port the user chose.
         * @return The port number.
         */
        quint16 port() const { return static_cast<quint16>(portSpin->value()); }

    private:
        /** @brief Input for the hostname or address. */
        QLineEdit* hostEdit;

        /** @brief Input for the port. */
        QSpinBox*  portSpin;
    };
}
