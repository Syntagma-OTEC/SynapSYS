#include "ForcePasswordPage.h"

#include "src/network/SocketManager.h"
#include "src/controllers/session/AuthController.h"
#include "src/ui/base/widgets/PasswordChecklist.h"
#include "src/ui/pages/login/LoginFields.h"
#include "src/ui/base/PlainText.h"

#include <QFrame>
#include <QLineEdit>
#include <QScrollArea>
#include <QVBoxLayout>

using namespace synapsys::ui::login;

ForcePasswordPage::ForcePasswordPage(const QString& userId, synapsys::network::SocketManager& socketManager,
                                     synapsys::controller::AuthController& auth, QWidget* parent)
    : Page(pageKey(), synapsys::ui::Scope::Session, parent), userId_(userId), socketManager_(socketManager), auth_(auth) {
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

    // The change this page started: sent with the new password's credential, or not.
    connect(&auth_, &synapsys::controller::AuthController::passwordChangeSent, this, [this](const QString& credential) {
        if (pending_) pendingNewHash_ = credential;
    });
    connect(&auth_, &synapsys::controller::AuthController::passwordChangeFailed, this, [this] {
        if (!pending_) return;
        pending_ = false;
        submit_->setEnabled(true);
        disconnect_->setEnabled(true);
        status_->setText(tr("errorMsg.credentialUnavailable"));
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

    pending_ = true;
    submit_->setEnabled(false);
    disconnect_->setEnabled(false);
    status_->setText(tr("label.submitting"));

    auth_.changePassword(userId_, current, next);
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
