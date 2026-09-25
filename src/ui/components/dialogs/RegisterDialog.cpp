#include "RegisterDialog.h"
#include "src/utils/AuthUtils.h"
#include <QVBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QFormLayout>

RegisterDialog::RegisterDialog(QWidget* parent)
    : QDialog(parent),
      usernameLineEdit(new QLineEdit(this)),
      passwordLineEdit(new QLineEdit(this)),
      inviteCodeLineEdit(new QLineEdit(this)),
      registerButton(new QPushButton(tr("label.registerButton"), this))
{
    passwordLineEdit->setEchoMode(QLineEdit::Password);

    QFormLayout* formLayout = new QFormLayout();
    formLayout->addRow(tr("label.usernameInput"), usernameLineEdit);
    formLayout->addRow(tr("label.passwordInput"), passwordLineEdit);
    formLayout->addRow(tr("label.inviteCodeInput"), inviteCodeLineEdit);

    QVBoxLayout* mainLayout = new QVBoxLayout(this);
    mainLayout->addLayout(formLayout);
    mainLayout->addWidget(registerButton);
    setLayout(mainLayout);

    setWindowTitle(tr("label.dialogTitle"));
    setMinimumSize(360, 180);

    connect(registerButton, &QPushButton::clicked, this, [this]() {
        if (usernameLineEdit->text().isEmpty() || passwordLineEdit->text().isEmpty() || inviteCodeLineEdit->text().isEmpty()) {
            QMessageBox::warning(this, tr("label.invalidInputTitle"), tr("label.invalidInputBody"));
            return;
        }
        accept();
    });
}

QString RegisterDialog::getUsername() const { return usernameLineEdit->text(); }

QString RegisterDialog::getPassword() const {
    // Plain text. AuthController derives both the transport hash and the
    // storage secret from it, which it cannot do from a hash.
    return passwordLineEdit->text();
}

QString RegisterDialog::getInviteCode() const {
    return inviteCodeLineEdit->text();
}