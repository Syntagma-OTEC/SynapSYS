#include "RecoveryForm.h"
#include "LoginFields.h"

#include "src/ui/components/elements/PasswordChecklist/PasswordChecklist.h"
#include "src/ui/pages/OverlayMessages.h"
#include "src/ui/PlainText.h"
#include "src/network/LocalVault.h"
#include "src/utils/Bip39.h"

#include <QButtonGroup>
#include <QEvent>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QRegularExpression>
#include <QTextEdit>

using namespace synapsys::ui::login;

namespace {
    constexpr int kByCode = 0;
    constexpr int kByPhrase = 1;
}

RecoveryForm::RecoveryForm(QWidget* parent) : QWidget(parent) {
    setObjectName("recoveryForm");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(6);

    heading_ = new QLabel(this);
    heading_->setObjectName("loginHeading");
    heading_->setAlignment(Qt::AlignCenter);

    subtitle_ = synapsys::ui::plainLabel(new QLabel(this));
    subtitle_->setObjectName("loginSubtitle");
    subtitle_->setAlignment(Qt::AlignCenter);
    subtitle_->setWordWrap(true);

    v->addWidget(heading_);
    v->addWidget(subtitle_);
    v->addSpacing(16);

    // The method: one chip each, the fields below following the choice.
    auto* chips = new QHBoxLayout;
    chips->setSpacing(6);

    byCode_ = new QPushButton(this);
    byPhrase_ = new QPushButton(this);
    methods_ = new QButtonGroup(this);
    for (QPushButton* chip : { byCode_, byPhrase_ }) {
        chip->setProperty("class", "chip");
        chip->setCheckable(true);
        chip->setCursor(Qt::PointingHandCursor);
        chips->addWidget(chip, 1);
    }

    methods_->addButton(byCode_, kByCode);
    methods_->addButton(byPhrase_, kByPhrase);
    byCode_->setChecked(true);
    v->addLayout(chips);
    v->addSpacing(14);

    account_ = new QLineEdit(this);
    accountLabel_ = fieldLabel(QString(), this);
    v->addWidget(accountLabel_);
    v->addWidget(account_);
    accountLabel_->setBuddy(account_);

    accountError_ = synapsys::ui::plainLabel(new QLabel(this));
    accountError_->setObjectName("fieldError");
    accountError_->setWordWrap(true);
    accountError_->hide();
    v->addWidget(accountError_);
    v->addSpacing(10);

    // Typing again is fixing it; the error goes until the next try.
    connect(account_, &QLineEdit::textEdited, accountError_, &QWidget::hide);

    // One method's fields shown at a time, the other hidden rather than
    // stacked, so the shorter one is not stretched to the taller's height.
    methodFields_ = new QWidget(this);
    methodFields_->setObjectName("recoveryMethods");
    auto* methodLayout = new QVBoxLayout(methodFields_);
    methodLayout->setContentsMargins(0, 0, 0, 0);
    methodLayout->setSpacing(0);

    auto* codePage = new QWidget(methodFields_);
    codePage->setObjectName("recoveryBackupCode");
    auto* codeLayout = new QVBoxLayout(codePage);
    codeLayout->setContentsMargins(0, 0, 0, 0);
    codeLayout->setSpacing(6);

    code_ = new QLineEdit(codePage);
    codeLabel_ = fieldLabel(QString(), codePage);
    addField(codeLayout, codeLabel_, code_);

    auto* phrasePage = new QWidget(methodFields_);
    phrasePage->setObjectName("recoverySeedPhrase");
    auto* phraseLayout = new QVBoxLayout(phrasePage);
    phraseLayout->setContentsMargins(0, 0, 0, 0);
    phraseLayout->setSpacing(6);

    phrase_ = new QTextEdit(phrasePage);
    phrase_->setAcceptRichText(false);
    phrase_->setTabChangesFocus(true);
    phrase_->setFixedHeight(76);
    phraseLabel_ = fieldLabel(QString(), phrasePage);
    addField(phraseLayout, phraseLabel_, phrase_);

    methodLayout->addWidget(codePage);
    methodLayout->addWidget(phrasePage);
    phrasePage->hide();
    v->addWidget(methodFields_);

    connect(methods_, &QButtonGroup::idClicked, this, [codePage, phrasePage](int id) {
        codePage->setVisible(id == kByCode);
        phrasePage->setVisible(id == kByPhrase);
    });

    newPassword_ = new QLineEdit(this);
    newPassword_->setEchoMode(QLineEdit::Password);
    addRevealToggle(newPassword_);
    confirm_ = new QLineEdit(this);
    confirm_->setEchoMode(QLineEdit::Password);

    // The new password's rules, on the card beside this one; the login page puts them there.
    // The username is not known here, only the account id.
    checklist_ = new PasswordChecklist(newPassword_, confirm_, this);

    newPasswordLabel_ = fieldLabel(QString(), this);
    confirmLabel_ = fieldLabel(QString(), this);

    addField(v, newPasswordLabel_, newPassword_);
    addField(v, confirmLabel_, confirm_);
    v->addSpacing(6);

    submit_ = new QPushButton(this);
    submit_->setObjectName("loginPrimary");
    submit_->setDefault(true);
    v->addWidget(submit_);
    v->addSpacing(8);

    back_ = linkButton(QString(), this);
    v->addWidget(back_, 0, Qt::AlignHCenter);

    connect(submit_, &QPushButton::clicked, this, &RecoveryForm::submit);
    for (QLineEdit* field : { account_, code_, newPassword_, confirm_ })
        connect(field, &QLineEdit::returnPressed, this, &RecoveryForm::submit);
    connect(back_, &QPushButton::clicked, this, &RecoveryForm::cancelled);

    retranslate();
}

void RecoveryForm::setServerName(const QString& serverName) {
    serverName_ = serverName;
    retranslate();
}

void RecoveryForm::clear() {
    // setText() rather than clear(), which leaves the text in the undo history.
    for (QLineEdit* field : { account_, code_, newPassword_, confirm_ }) field->setText(QString());
    hideRevealed(newPassword_);
    phrase_->clear();
    accountError_->hide();
}

void RecoveryForm::focusFirst() {
    account_->setFocus(Qt::OtherFocusReason);
}

void RecoveryForm::warn(const QString& title, const QString& body) {
    synapsys::ui::OverlayOptions options;
    options.scope = synapsys::ui::Scope::App;
    synapsys::ui::showNotice(this, QMessageBox::Warning, title, body, options);
}

void RecoveryForm::submit() {
    const QString accountId = account_->text().trimmed().toUpper();
    const QString newPassword = newPassword_->text();
    const QString confirmed = confirm_->text();
    const bool byCode = methods_->checkedId() == kByCode;
    const QString code = code_->text().trimmed().toUpper();
    const QString phraseRaw = phrase_->toPlainText().trimmed().toLower();

    if (accountId.isEmpty() || newPassword.isEmpty() || confirmed.isEmpty()
        || (byCode ? code.isEmpty() : phraseRaw.isEmpty())) {
        warn(tr("label.missingFieldsTitle"), tr("errorMsg.missingFields"));
        return;
    }

    // Checked here, beside the field: the server would only refuse it, and
    // the id also names files on this machine once the account is back.
    if (!synapsys::network::LocalVault::isAccountId(accountId)) {
        accountError_->setText(tr("errorMsg.invalidAccountId"));
        accountError_->show();
        account_->setFocus(Qt::OtherFocusReason);
        return;
    }

    accountError_->hide();
    if (newPassword != confirmed) {
        warn(tr("label.passwordMismatchTitle"), tr("errorMsg.passwordMismatch"));
        return;
    }

    if (!checklist_->satisfied()) {
        warn(tr("label.passwordWeakTitle"), tr("errorMsg.passwordWeak"));
        return;
    }

    if (byCode) {
        emit backupCodeRecoveryRequested(accountId, code, newPassword);
        return;
    }

    // In the one form it is checked and derived in, however it was typed.
    const QStringList words = synapsys::crypto::normalizedMnemonic({ phraseRaw });
    if (!synapsys::crypto::validateMnemonic(words)) {
        warn(tr("label.invalidPhraseTitle"), tr("errorMsg.invalidPhrase"));
        return;
    }

    // What it costs, said once more before it is spent: this device's direct
    // messages for the account go, whatever else happens.
    synapsys::ui::askToConfirm(this, tr("label.seedPhraseConfirmTitle"), tr("label.seedPhraseConfirmBody"),
                               [this, accountId, words, newPassword] {
                                   emit seedPhraseRecoveryRequested(accountId, words, newPassword);
                               });
}

void RecoveryForm::retranslate() {
    heading_->setText(tr("label.dialogTitle"));
    subtitle_->setText(serverName_.isEmpty() ? tr("label.noServerChosen") : tr("label.infoText"));
    byCode_->setText(tr("label.tabBackupCode"));
    byPhrase_->setText(tr("label.tabSeedPhrase"));

    accountLabel_->setText(tr("label.accountIdInput"));
    if (accountError_->isVisibleTo(this)) accountError_->setText(tr("errorMsg.invalidAccountId"));
    account_->setPlaceholderText(tr("placeholder.accountId"));

    codeLabel_->setText(tr("label.backupCodeInput"));
    code_->setPlaceholderText(tr("placeholder.backupCode"));
    phraseLabel_->setText(tr("label.seedPhraseInput"));
    phrase_->setPlaceholderText(tr("placeholder.seedPhrase"));

    newPasswordLabel_->setText(tr("label.newPasswordInput"));
    confirmLabel_->setText(tr("label.confirmPasswordInput"));

    submit_->setText(tr("label.recoverButton"));
    back_->setText(tr("button.backToSignIn"));
}

void RecoveryForm::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}
