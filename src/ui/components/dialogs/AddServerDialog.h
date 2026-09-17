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
    class AddServerDialog : public QDialog {
        Q_OBJECT
    public:
        explicit AddServerDialog(QWidget* parent = nullptr) : QDialog(parent) {
            setWindowTitle(QCoreApplication::translate("AddServerDialog", "dialog.addServer.title"));
            setMinimumWidth(300);

            hostEdit = new QLineEdit(this);
            portSpin = new QSpinBox(this);
            portSpin->setRange(1,65536);
            portSpin->setValue(1644);

            auto* form = new QFormLayout;
            form->addRow(tr("Host: "), hostEdit);
            form->addRow(tr("Port: "), portSpin);

            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
            connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

            auto* layout = new QVBoxLayout(this);
            layout->addLayout(form);
            layout->addWidget(buttons);
        }

        QString host() const { return hostEdit->text().trimmed(); }
        quint16 port() const { return static_cast<quint16>(portSpin->value()); }

    private:
        QLineEdit* hostEdit;
        QSpinBox*  portSpin;
    };
}
