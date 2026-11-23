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

using synapsys::controller::CodeRecoveryController;

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 480 - 2 * 8 - 2;

    /** @brief Most characters the field takes: a code with spaces or dashes as written down. */
    constexpr int kFieldMaxLength = 32;
}

BackupCodeDialog::BackupCodeDialog(CodeRecoveryController* recovery, QWidget* parent)
    : QDialog(parent), recovery_(recovery) {
    setObjectName("backupCodeDialog");
    setWindowTitle(tr("label.backupCodeTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title, and the cross that closes the pop-up.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* title = new QLabel(windowTitle(), this);
    title->setObjectName("devicePopupTitle");
    auto* close = new QPushButton(this);
    close->setObjectName("devicePopupClose");
    close->setIcon(synapsys::ui::tintedIcon(u"close", QStringLiteral("text-muted")));
    close->setIconSize(QSize(16, 16));
    close->setFixedSize(32, 32);
    close->setAccessibleName(tr("button.close"));
    close->setAutoDefault(false);
    head->addWidget(title, 1);
    head->addWidget(close);
    v->addLayout(head);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);

    auto* what = new QLabel(tr("label.backupCodeText"), this);
    what->setObjectName("devicePopupText");
    what->setWordWrap(true);
    v->addWidget(what);

    // The code, as the login page's recovery form takes it.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* name = new QLabel(tr("label.backupCodeField"), this);
    name->setObjectName("devicePopupFieldName");
    code_ = new QLineEdit(this);
    code_->setObjectName("devicePopupField");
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
    room_->setObjectName("devicePopupText");
    room_->setWordWrap(true);
    room_->hide();
    v->addWidget(room_);

    passwordBox_ = new QWidget(this);
    auto* passwordField = new QVBoxLayout(passwordBox_);
    passwordField->setContentsMargins(0, 0, 0, 0);
    passwordField->setSpacing(6);
    auto* passwordName = new QLabel(tr("label.backupCodePassword"), passwordBox_);
    passwordName->setObjectName("devicePopupFieldName");
    password_ = new QLineEdit(passwordBox_);
    password_->setObjectName("devicePopupField");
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
    error_ = synapsys::ui::plainLabel(new QLabel(this));
    error_->setObjectName("stepError");
    error_->setWordWrap(true);
    error_->hide();
    v->addWidget(error_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    cancel_ = new QPushButton(tr("button.cancel"), this);
    cancel_->setProperty("class", "secondary");
    continue_ = new QPushButton(tr("button.continue"), this);
    continue_->setObjectName("devicePopupConfirm");
    continue_->setEnabled(false);
    buttons->addWidget(cancel_);
    buttons->addWidget(continue_);
    v->addLayout(buttons);

    // Enter in the field goes on, once something is typed: the button is greyed out until then.
    continue_->setDefault(true);
    cancel_->setAutoDefault(false);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(continue_, &QPushButton::clicked, this, &BackupCodeDialog::submit);
    connect(code_, &QLineEdit::textChanged, this, [this] {
        updateContinue();
        error_->hide();
    });
    connect(password_, &QLineEdit::textChanged, this, [this] {
        updateContinue();
        error_->hide();
    });

    // The code's answer: opened, so the page shows the restore; or why not, said here.
    if (recovery_) {
        connect(recovery_, &CodeRecoveryController::stateChanged, this, [this](CodeRecoveryController::State state) {
            if (!busy_ || state == CodeRecoveryController::State::Opening || state == CodeRecoveryController::State::Failed)
                return;
            busy_ = false;
            accept();
        });
        connect(recovery_, &CodeRecoveryController::failed, this, [this](const QString& error) {
            if (!busy_) return;
            setBusy(false);
            showError(error);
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
    continue_->setEnabled(!busy_ && !code_->text().trimmed().isEmpty() && !passwordMissing);
}

void BackupCodeDialog::submit() {
    const QString typed = code_->text();
    const QString password = passwordBox_->isVisible() ? password_->text() : QString();
    if (busy_ || typed.trimmed().isEmpty() || !recovery_) return;
    if (passwordBox_->isVisible() && password.isEmpty()) return;

    // Checked here, as the recovery form checks it: what is not a code never leaves.
    if (synapsys::auth::normalizedBackupCode(typed).isEmpty()) {
        showError(QStringLiteral("INVALID_CODE"));
        return;
    }

    setBusy(true);
    error_->hide();

    // Refused at once (busy elsewhere, or no connection): failed() said why, or nothing will.
    if (!recovery_->openWithCode(typed, password) && busy_) {
        setBusy(false);
        showError(QStringLiteral("DISCONNECTED"));
    }
}

void BackupCodeDialog::setBusy(bool busy) {
    busy_ = busy;
    code_->setEnabled(!busy);
    password_->setEnabled(!busy);
    continue_->setText(busy ? tr("button.checkingCode") : tr("button.continue"));
    updateContinue();
}

void BackupCodeDialog::showError(const QString& error) {
    QString text;
    if (error == QLatin1String("INVALID_CODE"))      text = tr("errorMsg.backupCodeWrong");
    else if (error == QLatin1String("NO_WRAP"))      text = tr("errorMsg.backupCodeNoWrap");
    else if (error == QLatin1String("RATE_LIMITED")) text = tr("errorMsg.backupCodeRateLimited");
    else if (error == QLatin1String("TOO_MANY_DEVICES")) text = tr("errorMsg.backupCodeFull");
    else if (error == QLatin1String("NO_CREDENTIAL")) text = tr("errorMsg.backupCodeNoCredential");
    else                                             text = tr("errorMsg.backupCodeFailed");

    error_->setText(text);
    error_->show();
    code_->setFocus();
    code_->selectAll();
}

void BackupCodeDialog::showErrorForTests(const QString& code, const QString& error) {
    code_->setText(code);
    showError(error);
}
