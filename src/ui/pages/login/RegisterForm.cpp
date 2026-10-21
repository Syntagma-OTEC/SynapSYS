#include "RegisterForm.h"
#include "LoginFields.h"

#include "src/ui/components/elements/PasswordChecklist/PasswordChecklist.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/PlainText.h"

#include <QEvent>
#include <QLineEdit>

using namespace synapsys::ui::login;

RegisterForm::RegisterForm(QWidget* parent) : QWidget(parent) {
    setObjectName("registerForm");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    heading_ = new QLabel(this);
    heading_->setObjectName("loginHeading");
    heading_->setAlignment(Qt::AlignCenter);

    // Names the server, in its own words: shown as text, never as markup.
    subtitle_ = synapsys::ui::plainLabel(new QLabel(this));
    subtitle_->setObjectName("loginSubtitle");
    subtitle_->setAlignment(Qt::AlignCenter);
    subtitle_->setWordWrap(true);

    v->addWidget(heading_);
    v->addWidget(subtitle_);
    v->addSpacing(22);

    username_ = new QLineEdit(this);
    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    addRevealToggle(password_);
    confirm_ = new QLineEdit(this);
    confirm_->setEchoMode(QLineEdit::Password);
    invite_ = new QLineEdit(this);

    usernameLabel_ = fieldLabel(QString(), this);
    passwordLabel_ = fieldLabel(QString(), this);
    confirmLabel_ = fieldLabel(QString(), this);
    inviteLabel_ = fieldLabel(QString(), this);

    addField(v, usernameLabel_, username_);
    addField(v, passwordLabel_, password_);
    addField(v, confirmLabel_, confirm_);
    addField(v, inviteLabel_, invite_);
    v->addSpacing(6);

    // The password's rules, on the card beside this one; the login page puts them there.
    checklist_ = new PasswordChecklist(password_, confirm_, this);
    checklist_->followUsername(username_);
    connect(checklist_, &PasswordChecklist::changed, this, &RegisterForm::updateSubmit);

    submit_ = new QPushButton(this);
    submit_->setObjectName("loginPrimary");
    submit_->setDefault(true);
    v->addWidget(submit_);
    v->addSpacing(8);

    back_ = linkButton(QString(), this);
    v->addWidget(back_, 0, Qt::AlignHCenter);

    connect(submit_, &QPushButton::clicked, this, &RegisterForm::submit);
    for (QLineEdit* field : { username_, password_, confirm_, invite_ }) {
        connect(field, &QLineEdit::returnPressed, this, &RegisterForm::submit);
        connect(field, &QLineEdit::textChanged, this, &RegisterForm::updateSubmit);
    }
    connect(back_, &QPushButton::clicked, this, &RegisterForm::cancelled);

    retranslate();
    updateSubmit();
}

void RegisterForm::updateSubmit() {
    submit_->setEnabled(!username_->text().trimmed().isEmpty() && !invite_->text().trimmed().isEmpty() && checklist_->satisfied());
}

void RegisterForm::setServerName(const QString& serverName) {
    serverName_ = serverName;
    retranslate();
}

void RegisterForm::clear() {
    // setText() rather than clear(), which leaves the text in the undo history.
    for (QLineEdit* field : { username_, password_, confirm_, invite_ }) field->setText(QString());
    hideRevealed(password_);
}

void RegisterForm::focusFirst() {
    username_->setFocus(Qt::OtherFocusReason);
}

void RegisterForm::submit() {
    // Enter in a field arrives here whatever the button says: the same rules as the button.
    if (!submit_->isEnabled()) return;

    if (username_->text().isEmpty() || password_->text().isEmpty() || invite_->text().isEmpty()) {
        synapsys::ui::OverlayOptions options;
        options.scope = synapsys::ui::Scope::App;
        synapsys::ui::showNotice(this, QMessageBox::Warning, tr("label.invalidInputTitle"), tr("label.invalidInputBody"), options);
        return;
    }

    emit submitted(username_->text(), password_->text(), invite_->text());
}

void RegisterForm::retranslate() {
    heading_->setText(tr("label.dialogTitle"));
    // One call: a server named "%2" must not take a number's place.
    subtitle_->setText(serverName_.isEmpty()
                           ? tr("label.noServerChosen")
                           : tr("label.registerOnStep").arg(serverName_, QStringLiteral("1"),
                                                            QString::number(synapsys::ui::login::kRegistrationSteps)));
    usernameLabel_->setText(tr("label.usernameInput"));
    passwordLabel_->setText(tr("label.passwordInput"));
    confirmLabel_->setText(tr("label.confirmPasswordInput"));
    inviteLabel_->setText(tr("label.inviteCodeInput"));
    submit_->setText(tr("label.registerButton"));
    back_->setText(tr("button.backToSignIn"));
}

void RegisterForm::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}
