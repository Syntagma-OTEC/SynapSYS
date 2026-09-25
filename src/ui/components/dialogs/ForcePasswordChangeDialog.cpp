#include "ForcePasswordChangeDialog.h"

#include "src/network/SocketManager.h"
#include "src/utils/AuthUtils.h"

#include <QCloseEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

ForcePasswordChangeDialog::ForcePasswordChangeDialog(const QString& userId,
                                                     synapsys::network::SocketManager& socketManager,
                                                     QWidget* parent)
    : QDialog(parent), userId_(userId), socketManager_(socketManager)
{
    setWindowTitle(tr("dialog.forcePasswordChange.title"));
    setModal(true);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto* layout = new QVBoxLayout(this);

    auto* intro = new QLabel(tr("label.forcePasswordChangeIntro"), this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* form = new QFormLayout;
    currentPassword_ = new QLineEdit(this);
    newPassword_     = new QLineEdit(this);
    confirmPassword_ = new QLineEdit(this);
    for (QLineEdit* e : { currentPassword_, newPassword_, confirmPassword_ })
        e->setEchoMode(QLineEdit::Password);
    form->addRow(tr("label.currentPasswordInput"), currentPassword_);
    form->addRow(tr("label.newPasswordInput"),     newPassword_);
    form->addRow(tr("label.confirmPasswordInput"), confirmPassword_);
    layout->addLayout(form);

    status_ = new QLabel(this);
    status_->setWordWrap(true);
    status_->setObjectName(QStringLiteral("statusLabel"));
    layout->addWidget(status_);

    submit_ = new QPushButton(tr("button.setPassword"), this);
    submit_->setDefault(true);
    layout->addWidget(submit_);

    connect(submit_, &QPushButton::clicked, this, &ForcePasswordChangeDialog::onSubmit);
}

void ForcePasswordChangeDialog::onSubmit() {
    const std::string current = trim_copy(currentPassword_->text().toStdString());
    const std::string next    = trim_copy(newPassword_->text().toStdString());
    const std::string confirm = trim_copy(confirmPassword_->text().toStdString());

    if (current.empty() || next.empty() || confirm.empty()) {
        status_->setText(tr("errorMsg.missingPasswordFields"));
        return;
    }
    if (next != confirm) {
        status_->setText(tr("errorMsg.passwordMismatch"));
        return;
    }
    if (next == current) {
        status_->setText(tr("errorMsg.passwordUnchanged"));
        return;
    }

    // Transport hashes for the server; storage secrets for the vault. The
    // one-time password the server printed was never used for a vault, so
    // the legacy secret is offered only for completeness.
    const QString currentHash = QString::fromStdString(hashPassword(current));
    const QString newHash     = QString::fromStdString(hashPassword(next));
    const QString oldSecret   = QString::fromStdString(storageSecretFor(current));
    const QString newSecret   = QString::fromStdString(storageSecretFor(next));

    pending_ = true;
    pendingNewHash_ = newHash;
    submit_->setEnabled(false);
    status_->setText(tr("label.submitting"));

    emit passwordChangeSubmitted(oldSecret, newSecret, currentHash);
    socketManager_.sendUpdateProfile(userId_, QString(), currentHash, newHash, QString(), QString());
}

void ForcePasswordChangeDialog::onUpdateSucceeded() {
    pending_ = false;
    done_ = true;
    emit passwordSet(pendingNewHash_);
    pendingNewHash_.clear();
    accept();
}

void ForcePasswordChangeDialog::onUpdateFailed(const QString& error) {
    pending_ = false;
    pendingNewHash_.clear();
    submit_->setEnabled(true);
    status_->setText(error);
}

void ForcePasswordChangeDialog::closeEvent(QCloseEvent* event) {
    if (pending_) { event->ignore(); return; }
    if (!done_) emit abandoned();
    QDialog::closeEvent(event);
}

void ForcePasswordChangeDialog::reject() {
    if (pending_) return;
    if (!done_) emit abandoned();
    QDialog::reject();
}
