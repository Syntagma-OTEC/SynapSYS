/**
 * @file PasswordConfirmDialog.cpp
 * @brief Implementation of PasswordConfirmDialog.h.
 * @author SashexSRB
 */

#include "PasswordConfirmDialog.h"

#include "SecretField.h"

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace synapsys::ui {

PasswordConfirmDialog::PasswordConfirmDialog(const QString& objectName, const QString& title, const QString& text,
                                             const QString& fieldLabel, const QString& confirm, bool destructive, QWidget* parent)
    : PopupDialog(objectName, title, false, parent) {
    QVBoxLayout* v = body();
    addText(text);
    parts_ = new QVBoxLayout;
    parts_->setSpacing(14);
    v->addLayout(parts_);
    field_ = new SecretField(fieldLabel, this);
    v->addWidget(field_);
    v->addWidget(errorLabel());

    // Enter in the field goes on, once a password is there; never for what cannot be undone.
    confirm_ = addButtons(confirm, QString(), destructive, !destructive);
    connect(confirm_, &QPushButton::clicked, this, [this] {
        const QString password = field_->text();
        if (busy() || password.isEmpty()) return;
        setBusy(true);
        errorLabel()->hide();
        submit(password);
    });
    connect(field_->edit(), &QLineEdit::textChanged, this, [this] {
        errorLabel()->hide();
        refresh();
    });
    refresh();
    field_->edit()->setFocus();
}

void PasswordConfirmDialog::finish() {
    if (!busy()) return;
    PopupDialog::setBusy(false);
    accept();
}

void PasswordConfirmDialog::refuse(const QString& text) {
    setBusy(false);
    showError(text);
    field_->edit()->setFocus();
    field_->edit()->selectAll();
}

void PasswordConfirmDialog::setBusy(bool busy) {
    PopupDialog::setBusy(busy);
    field_->setEnabled(!busy);
    cancelButton()->setEnabled(!busy);
    refresh();
}

void PasswordConfirmDialog::refresh() {
    confirm_->setEnabled(!busy() && !field_->text().isEmpty());
}

}
