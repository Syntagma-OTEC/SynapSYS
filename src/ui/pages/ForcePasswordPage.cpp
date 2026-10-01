#include "ForcePasswordPage.h"

#include "src/network/SocketManager.h"
#include "src/ui/pages/login/LoginFields.h"
#include "src/utils/AuthUtils.h"

#include <QLineEdit>

using namespace synapsys::ui::login;

ForcePasswordPage::ForcePasswordPage(const QString& userId, synapsys::network::SocketManager& socketManager, QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::Session, parent), userId_(userId), socketManager_(socketManager) {
    // No closing it: a password, or disconnecting.
    setClosable(false);
    setContentMaximumWidth(520);

    auto* v = new QVBoxLayout(body());
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    intro_ = new QLabel(body());
    intro_->setWordWrap(true);
    v->addWidget(intro_);
    v->addSpacing(16);

    currentPassword_ = new QLineEdit(body());
    newPassword_     = new QLineEdit(body());
    confirmPassword_ = new QLineEdit(body());
    for (QLineEdit* e : { currentPassword_, newPassword_, confirmPassword_ }) {
        e->setEchoMode(QLineEdit::Password);
        connect(e, &QLineEdit::returnPressed, this, &ForcePasswordPage::submit);
    }
    currentLabel_ = fieldLabel(QString(), body());
    newLabel_ = fieldLabel(QString(), body());
    confirmLabel_ = fieldLabel(QString(), body());
    addField(v, currentLabel_, currentPassword_);
    addField(v, newLabel_, newPassword_);
    addField(v, confirmLabel_, confirmPassword_);

    status_ = new QLabel(body());
    status_->setWordWrap(true);
    status_->setObjectName(QStringLiteral("statusLabel"));
    v->addWidget(status_);
    v->addSpacing(6);

    submit_ = new QPushButton(body());
    submit_->setObjectName("loginPrimary");
    v->addWidget(submit_);
    v->addSpacing(8);
    disconnect_ = linkButton(QString(), body());
    v->addWidget(disconnect_, 0, Qt::AlignHCenter);
    v->addStretch(1);

    connect(submit_, &QPushButton::clicked, this, &ForcePasswordPage::submit);
    connect(disconnect_, &QPushButton::clicked, this, [this] {
        if (!pending_) emit abandoned();
    });
    retranslate();
}

void ForcePasswordPage::submit() {
    if (pending_) return;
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
    disconnect_->setEnabled(false);
    status_->setText(tr("label.submitting"));

    emit passwordChangeSubmitted(oldSecret, newSecret, currentHash);
    socketManager_.sendUpdateProfile(userId_, QString(), currentHash, newHash, QString(), QString());
}

void ForcePasswordPage::onUpdateSucceeded() {
    if (!pending_) return;
    pending_ = false;
    emit passwordSet(pendingNewHash_);
    pendingNewHash_.clear();
    requestClose();
}

void ForcePasswordPage::onUpdateFailed(const QString& error) {
    if (!pending_) return;
    pending_ = false;
    pendingNewHash_.clear();
    submit_->setEnabled(true);
    disconnect_->setEnabled(true);
    status_->setText(error);
}

void ForcePasswordPage::retranslate() {
    setTitle(tr("dialog.forcePasswordChange.title"));
    intro_->setText(tr("label.forcePasswordChangeIntro"));
    currentLabel_->setText(tr("label.currentPasswordInput"));
    newLabel_->setText(tr("label.newPasswordInput"));
    confirmLabel_->setText(tr("label.confirmPasswordInput"));
    submit_->setText(tr("button.setPassword"));
    disconnect_->setText(tr("button.disconnect"));
}
