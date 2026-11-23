#include "ServerSignInDialog.h"

#include "src/ui/base/PlainText.h"
#include "src/crypto/PasswordPolicy.h"
#include "src/shared/UsernamePolicy.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

ServerSignInDialog::ServerSignInDialog(Reason reason, const QString& server, const QString& address, const QString& other,
                                       const QString& username, QWidget* parent)
    : QDialog(parent) {
    setObjectName(QStringLiteral("serverSignInDialog"));
    // One call each: a server named "%2" must not take the other's place.
    setWindowTitle(tr("label.signInTo").arg(server));
    setMinimumWidth(380);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(20, 16, 20, 12);
    v->setSpacing(10);

    auto* title = synapsys::ui::plainLabel(new QLabel(windowTitle(), this));
    title->setObjectName(QStringLiteral("ownCodeTitle"));
    auto* where = synapsys::ui::plainLabel(new QLabel(reason == Reason::Switch ? tr("label.signInStillOn").arg(address, other)
                                                                                : tr("label.signInAfterFailed").arg(other, server), this));
    where->setObjectName(QStringLiteral("memberNote"));
    where->setWordWrap(true);
    v->addWidget(title);
    v->addWidget(where);

    auto field = [this, v](const QString& label, QLineEdit* edit) {
        auto* block = new QVBoxLayout;
        block->setSpacing(5);
        auto* name = new QLabel(label, this);
        name->setObjectName(QStringLiteral("ownCodeLabel"));
        name->setBuddy(edit);
        block->addWidget(name);
        block->addWidget(edit);
        v->addLayout(block);
    };

    username_ = new QLineEdit(username, this);
    username_->setMaxLength(synapsys::utils::kUsernameMaxLength);
    field(tr("label.signInUsername"), username_);

    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    password_->setMaxLength(synapsys::utils::kPasswordMaxLength);
    field(tr("label.signInPassword"), password_);

    remember_ = new QCheckBox(tr("label.staySignedIn"), this);
    remember_->setChecked(true);
    v->addWidget(remember_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    confirm_ = new QPushButton(reason == Reason::Switch ? tr("button.signInAndSwitch") : tr("button.signIn"), this);
    confirm_->setProperty("class", "primary");
    confirm_->setDefault(true);
    confirm_->setEnabled(false);
    buttons->addWidget(cancel);
    buttons->addWidget(confirm_);
    v->addSpacing(4);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(confirm_, &QPushButton::clicked, this, &QDialog::accept);
    auto ready = [this] { confirm_->setEnabled(!username_->text().trimmed().isEmpty() && !password_->text().isEmpty()); };
    connect(username_, &QLineEdit::textChanged, this, ready);
    connect(password_, &QLineEdit::textChanged, this, ready);

    if (username.isEmpty()) username_->setFocus();
    else password_->setFocus();
}

ServerSignInDialog::~ServerSignInDialog() {
    password_->clear();
}

QString ServerSignInDialog::username() const {
    return username_->text().trimmed();
}

QString ServerSignInDialog::takePassword() {
    const QString password = password_->text();
    password_->clear();
    return password;
}

bool ServerSignInDialog::remember() const {
    return remember_->isChecked();
}
