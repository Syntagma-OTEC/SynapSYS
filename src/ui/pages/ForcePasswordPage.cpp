#include "ForcePasswordPage.h"

#include "src/network/SocketManager.h"
#include "src/ui/components/elements/PasswordChecklist/PasswordChecklist.h"
#include "src/ui/pages/login/LoginFields.h"
#include "src/ui/PlainText.h"
#include "src/crypto/AuthUtils.h"

#include <QFrame>
#include <QLineEdit>
#include <QScrollArea>
#include <QVBoxLayout>

using namespace synapsys::ui::login;

ForcePasswordPage::ForcePasswordPage(const QString& userId, synapsys::network::SocketManager& socketManager, QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::Session, parent), userId_(userId), socketManager_(socketManager) {
    // No closing it: a password, or disconnecting.
    setClosable(false);
    setContentMaximumWidth(520);

    // The form scrolls in a short window rather than making it taller.
    auto* bodyLayout = new QVBoxLayout(body());
    bodyLayout->setContentsMargins(0, 0, 0, 0);

    auto* scroll = new QScrollArea(body());
    scroll->setObjectName("forcePasswordScroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    bodyLayout->addWidget(scroll);

    auto* form = new QWidget;
    form->setObjectName("forcePasswordForm");
    scroll->setWidget(form);

    auto* v = new QVBoxLayout(form);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    intro_ = new QLabel(form);
    intro_->setWordWrap(true);
    v->addWidget(intro_);
    v->addSpacing(16);

    currentPassword_ = new QLineEdit(form);
    newPassword_     = new QLineEdit(form);
    confirmPassword_ = new QLineEdit(form);
    for (QLineEdit* e : { currentPassword_, newPassword_, confirmPassword_ }) {
        e->setEchoMode(QLineEdit::Password);
        connect(e, &QLineEdit::returnPressed, this, &ForcePasswordPage::submit);
    }

    currentLabel_ = fieldLabel(QString(), form);
    newLabel_ = fieldLabel(QString(), form);
    confirmLabel_ = fieldLabel(QString(), form);

    addRevealToggle(newPassword_);
    addField(v, currentLabel_, currentPassword_);
    addField(v, newLabel_, newPassword_);
    addField(v, confirmLabel_, confirmPassword_);

    // What the new password has to be, ticked off as it is typed.
    checklist_ = new PasswordChecklist(newPassword_, confirmPassword_, form);
    v->addWidget(checklist_);
    v->addSpacing(10);

    // The error can be the server's own words: shown as text.
    status_ = synapsys::ui::plainLabel(new QLabel(form));
    status_->setWordWrap(true);
    status_->setObjectName(QStringLiteral("statusLabel"));
    v->addWidget(status_);
    v->addSpacing(6);

    submit_ = new QPushButton(form);
    submit_->setObjectName("stepNext");
    v->addWidget(submit_);
    v->addSpacing(8);

    disconnect_ = linkButton(QString(), form);
    v->addWidget(disconnect_, 0, Qt::AlignHCenter);
    v->addStretch(1);

    connect(submit_, &QPushButton::clicked, this, &ForcePasswordPage::submit);
    connect(disconnect_, &QPushButton::clicked, this, [this] {
        if (!pending_) emit abandoned();
    });

    // A change whose connection ended gets no answer: the page is let go
    // again, or it would sit there with both buttons dead.
    connect(&socketManager_, &synapsys::network::SocketManager::connectionEnded, this, [this] {
        if (!pending_) return;
        pending_ = false;
        pendingNewHash_.clear();
        submit_->setEnabled(true);
        disconnect_->setEnabled(true);
        status_->setText(tr("label.connectionEnded"));
    });

    retranslate();
}

void ForcePasswordPage::setUsername(const QString& username) {
    checklist_->setUsername(username);
}

void ForcePasswordPage::submit() {
    if (pending_) return;

    // Exactly as typed, as the login takes it.
    const QString current = currentPassword_->text();
    const QString next    = newPassword_->text();
    const QString confirm = confirmPassword_->text();

    if (current.trimmed().isEmpty() || next.trimmed().isEmpty() || confirm.isEmpty()) {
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
    if (!checklist_->satisfied()) {
        status_->setText(tr("errorMsg.passwordWeak"));
        return;
    }

    // Storage secrets for the vault, now; credentials for the server on a
    // worker (Argon2id), the page waiting meanwhile.
    const QString oldSecret = storageSecretFor(current);
    const QString newSecret = storageSecretFor(next);

    pending_ = true;
    submit_->setEnabled(false);
    disconnect_->setEnabled(false);
    status_->setText(tr("label.submitting"));

    socketManager_.credentialsFor({ current, next }, this, [this, oldSecret, newSecret](const QStringList& hashes) {
        // The connection ended while the worker was at it: nothing to send on.
        if (!pending_) return;

        if (hashes.size() != 2 || hashes.at(0).isEmpty() || hashes.at(1).isEmpty()) {
            pending_ = false;
            submit_->setEnabled(true);
            disconnect_->setEnabled(true);
            status_->setText(tr("errorMsg.credentialUnavailable"));
            return;
        }

        pendingNewHash_ = hashes.at(1);
        emit passwordChangeSubmitted(oldSecret, newSecret);
        socketManager_.sendUpdateProfile(userId_, QString(), hashes.at(0), hashes.at(1), QString(), QString());
    });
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
