#include "CodePasswordDialog.h"
#include "src/controllers/session/AuthController.h"
#include "src/theme/Typography.h"

#include "src/network/SocketManager.h"
#include "src/ui/base/PlainText.h"
#include "src/crypto/SecretWipe.h"
#include "src/crypto/ApoptosisCode.h"
#include "src/crypto/PasswordPolicy.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

CodePasswordDialog::CodePasswordDialog(Change change, synapsys::network::SocketManager& socketManager,
                                       synapsys::controller::AuthController& auth, QWidget* parent)
    : QDialog(parent), change_(change), socketManager_(socketManager), auth_(auth) {
    setObjectName("codePasswordDialog");
    const bool newCode = change_ == Change::NewCode;
    setWindowTitle(newCode ? tr("label.newCodeTitle") : tr("label.removeExtraTitle"));
    setMinimumWidth(480);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(28, 24, 28, 24);
    v->setSpacing(14);

    auto* title = new QLabel(windowTitle(), this);
    title->setObjectName("ownCodeTitle");
    auto* intro = new QLabel(newCode ? tr("label.newCodeIntro") : tr("label.removeExtraIntro"), this);
    intro->setObjectName("memberNote");
    intro->setWordWrap(true);
    v->addWidget(title);
    v->addWidget(intro);

    // The new code, shown once, with its copy button: it works once the password says so.
    if (newCode) {
        code_ = synapsys::utils::newApoptosisCode();
        auto* box = synapsys::ui::plainLabel(new QLabel(code_, this));
        box->setObjectName("stepCodeBox");
        box->setAlignment(Qt::AlignCenter);
        box->setTextInteractionFlags(Qt::TextSelectableByMouse);
        QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        box->setFont(synapsys::theme::textFont(synapsys::theme::Text::Title, mono));
        box->setMinimumHeight(52);
        v->addWidget(box);

        auto* copy = new QPushButton(tr("button.copy"), this);
        copy->setProperty("class", "secondary");
        connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(code_); });
        v->addWidget(copy, 0, Qt::AlignLeft);
    }

    auto* passwordBlock = new QVBoxLayout;
    passwordBlock->setSpacing(6);
    auto* label = new QLabel(tr("label.password"), this);
    label->setObjectName("ownCodeLabel");
    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    label->setBuddy(password_);
    passwordBlock->addWidget(label);
    passwordBlock->addWidget(password_);
    v->addLayout(passwordBlock);

    error_ = new QLabel(this);
    error_->setObjectName("stepError");
    error_->setWordWrap(true);
    error_->setTextFormat(Qt::PlainText);
    error_->hide();
    v->addWidget(error_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    cancel_ = new QPushButton(tr("button.cancel"), this);
    cancel_->setProperty("class", "secondary");
    confirm_ = new QPushButton(newCode ? tr("button.useThisCode") : tr("button.removeExtra"), this);
    confirm_->setProperty("class", newCode ? "primary" : "destructive");
    confirm_->setEnabled(false);
    // Not the default: Enter in the field must not remove anything.
    cancel_->setDefault(true);
    buttons->addWidget(cancel_);
    buttons->addWidget(confirm_);
    v->addSpacing(4);
    v->addLayout(buttons);

    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(confirm_, &QPushButton::clicked, this, &CodePasswordDialog::submit);
    connect(password_, &QLineEdit::textChanged, this, [this](const QString& text) {
        confirm_->setEnabled(!text.isEmpty());
    });

    // The answer to what this dialog sent, while it is open.
    connect(&socketManager_, &synapsys::network::SocketManager::apoptosisAnswered, this, [this](bool ok, const QString& error) {
        if (password_->isEnabled()) return;
        if (ok) {
            accept();
            return;
        }
        password_->setEnabled(true);
        cancel_->setEnabled(true);
        confirm_->setEnabled(!password_->text().isEmpty());
        error_->setText(error);
        error_->show();
    });

    // A connection that ends meanwhile never answers: the dialog is let go again.
    connect(&socketManager_, &synapsys::network::SocketManager::connectionEnded, this, [this] {
        if (password_->isEnabled()) return;
        password_->setEnabled(true);
        cancel_->setEnabled(true);
        confirm_->setEnabled(!password_->text().isEmpty());
        error_->setText(tr("label.connectionEnded"));
        error_->show();
    });

    password_->setFocus();
}

CodePasswordDialog::~CodePasswordDialog() {
    // Off the clipboard too, if it is still there.
    QClipboard* clipboard = QApplication::clipboard();
    if (!code_.isEmpty() && clipboard->text() == code_) clipboard->clear();
    password_->clear();
    synapsys::crypto::wipeShared(code_);
}

void CodePasswordDialog::submit() {
    if (password_->text().isEmpty() || !password_->isEnabled()) return;

    // Held still until the server answers.
    password_->setEnabled(false);
    cancel_->setEnabled(false);
    confirm_->setEnabled(false);
    error_->hide();

    // A copy of its own: the derivation may still run when this dialog goes
    // and overwrites its code.
    if (change_ == Change::NewCode)
        auth_.setApoptosisCode(password_->text(), QString(code_.constData(), code_.size()), false);
    else auth_.removeApoptosisCode(password_->text());
}
