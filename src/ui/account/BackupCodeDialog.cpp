#include "BackupCodeDialog.h"

#include "src/controllers/devices/CodeRecoveryController.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/shared/LoginCredential.h"
#include "src/crypto/PasswordPolicy.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include "src/theme/Typography.h"
#include "src/ui/base/dialogs/PopupDialog.h"

using synapsys::controller::CodeRecoveryController;

namespace {

    /** @brief Most characters the field takes: a code with spaces or dashes as written down. */
    constexpr int kFieldMaxLength = 32;
}

BackupCodeDialog::BackupCodeDialog(CodeRecoveryController* recovery, QWidget* parent)
    : PopupDialog("backupCodeDialog", tr("label.backupCodeTitle"), true, parent), recovery_(recovery) {
    QVBoxLayout* v = body();


    addText(tr("label.backupCodeText"));

    // The code, as the login page's recovery form takes it.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* name = new QLabel(tr("label.backupCodeField"), this);
    name->setObjectName("popupFieldName");
    code_ = new QLineEdit(this);
    code_->setObjectName("popupField");
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    code_->setFont(synapsys::theme::textFont(synapsys::theme::Text::Body, mono));
    code_->setPlaceholderText(tr("placeholder.backupCode"));
    code_->setMaxLength(kFieldMaxLength);
    code_->setFixedHeight(40);
    code_->setAccessibleName(name->text());
    name->setBuddy(code_);
    field->addWidget(name);
    field->addWidget(code_);
    v->addLayout(field);

    // A full list: the device used longest ago makes room; the password for the rest of that removal,
    // as the removal pop-up asks for it, when no password sign-in left one to use.
    room_ = new QLabel(this);
    room_->setObjectName("popupText");
    room_->setWordWrap(true);
    room_->hide();
    v->addWidget(room_);

    passwordBox_ = new QWidget(this);
    auto* passwordField = new QVBoxLayout(passwordBox_);
    passwordField->setContentsMargins(0, 0, 0, 0);
    passwordField->setSpacing(6);
    auto* passwordName = new QLabel(tr("label.backupCodePassword"), passwordBox_);
    passwordName->setObjectName("popupFieldName");
    password_ = new QLineEdit(passwordBox_);
    password_->setObjectName("popupField");
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    password_->setFixedHeight(40);
    password_->setAccessibleName(passwordName->text());
    passwordName->setBuddy(password_);
    passwordField->addWidget(passwordName);
    passwordField->addWidget(password_);
    passwordBox_->hide();
    v->addWidget(passwordBox_);

    // Why the last try did not go through.
    v->addWidget(errorLabel());

    // Enter in the field goes on, once something is typed: the button is greyed out until then.
    continue_ = addButtons(tr("button.continue"));
    continue_->setEnabled(false);
    connect(continue_, &QPushButton::clicked, this, &BackupCodeDialog::submit);
    connect(code_, &QLineEdit::textChanged, this, [this] {
        updateContinue();
        errorLabel()->hide();
    });
    connect(password_, &QLineEdit::textChanged, this, [this] {
        updateContinue();
        errorLabel()->hide();
    });

    // The code's answer: opened, so the page shows the restore; or why not, said here.
    if (recovery_) {
        connect(recovery_, &CodeRecoveryController::stateChanged, this, [this](CodeRecoveryController::State state) {
            if (!busy() || state == CodeRecoveryController::State::Opening || state == CodeRecoveryController::State::Failed)
                return;
            PopupDialog::setBusy(false);
            accept();
        });
        connect(recovery_, &CodeRecoveryController::failed, this, [this](const QString& error) {
            if (!busy()) return;
            setBusy(false);
            showRefusal(error);
            if (recovery_) recovery_->clearError();
        });

        // The list, fetched now: whether this device takes another's place.
        connect(recovery_, &CodeRecoveryController::roomChanged, this, [this] {
            if (recovery_) showRoom(recovery_->roomNeeded(), recovery_->roomPasswordNeeded());
        });
        recovery_->prepareCodeOpen();
    }

    code_->setFocus();
}

BackupCodeDialog::~BackupCodeDialog() {
    code_->clear();
    password_->clear();
}

void BackupCodeDialog::showRoom(bool needed, bool password) {
    room_->setText(password ? tr("label.backupCodeRoomPassword") : tr("label.backupCodeRoom"));
    room_->setVisible(needed);
    passwordBox_->setVisible(needed && password);
    updateContinue();
    adjustSize();
}

void BackupCodeDialog::showRoomForTests(bool password) {
    showRoom(true, password);
}

void BackupCodeDialog::updateContinue() {
    const bool passwordMissing = passwordBox_->isVisible() && password_->text().isEmpty();
    continue_->setEnabled(!busy() && !code_->text().trimmed().isEmpty() && !passwordMissing);
}

void BackupCodeDialog::submit() {
    const QString typed = code_->text();
    const QString password = passwordBox_->isVisible() ? password_->text() : QString();
    if (busy() || typed.trimmed().isEmpty() || !recovery_) return;
    if (passwordBox_->isVisible() && password.isEmpty()) return;

    // Checked here, as the recovery form checks it: what is not a code never leaves.
    if (synapsys::auth::normalizedBackupCode(typed).isEmpty()) {
        showRefusal(QStringLiteral("INVALID_CODE"));
        return;
    }

    setBusy(true);
    errorLabel()->hide();

    // Refused at once (busy elsewhere, or no connection): failed() said why, or nothing will.
    if (!recovery_->openWithCode(typed, password) && busy()) {
        setBusy(false);
        showRefusal(QStringLiteral("DISCONNECTED"));
    }
}

void BackupCodeDialog::setBusy(bool busy) {
    PopupDialog::setBusy(busy);
    code_->setEnabled(!busy);
    password_->setEnabled(!busy);
    continue_->setText(busy ? tr("button.checkingCode") : tr("button.continue"));
    updateContinue();
}

void BackupCodeDialog::showRefusal(const QString& error) {
    QString text;
    if (error == QLatin1String("INVALID_CODE"))      text = tr("errorMsg.backupCodeWrong");
    else if (error == QLatin1String("NO_WRAP"))      text = tr("errorMsg.backupCodeNoWrap");
    else if (error == QLatin1String("RATE_LIMITED")) text = tr("errorMsg.backupCodeRateLimited");
    else if (error == QLatin1String("TOO_MANY_DEVICES")) text = tr("errorMsg.backupCodeFull");
    else if (error == QLatin1String("NO_CREDENTIAL")) text = tr("errorMsg.backupCodeNoCredential");
    else                                             text = tr("errorMsg.backupCodeFailed");

    showError(text);
    code_->setFocus();
    code_->selectAll();
}

void BackupCodeDialog::showErrorForTests(const QString& code, const QString& error) {
    code_->setText(code);
    showRefusal(error);
}
