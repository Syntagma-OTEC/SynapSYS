#include "ServerSignInDialog.h"

#include "src/ui/base/PlainText.h"
#include "src/shared/UsernamePolicy.h"
#include "src/ui/base/dialogs/SecretField.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <utility>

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

    auto* block = new QVBoxLayout;
    block->setSpacing(6);
    auto* name = new QLabel(tr("label.signInUsername"), this);
    name->setObjectName(QStringLiteral("popupFieldName"));
    username_ = new QLineEdit(username, this);
    username_->setObjectName(QStringLiteral("popupField"));
    username_->setFixedHeight(40);
    username_->setMaxLength(synapsys::utils::kUsernameMaxLength);
    name->setBuddy(username_);
    block->addWidget(name);
    block->addWidget(username_);
    v->addLayout(block);

    password_ = new synapsys::ui::SecretField(tr("label.signInPassword"), this);
    v->addWidget(password_);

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
    // Taken now: the field empties itself as the pop-up closes.
    connect(confirm_, &QPushButton::clicked, this, [this] {
        taken_ = password_->text();
        accept();
    });
    auto ready = [this] { confirm_->setEnabled(!username_->text().trimmed().isEmpty() && !password_->text().isEmpty()); };
    connect(username_, &QLineEdit::textChanged, this, ready);
    connect(password_->edit(), &QLineEdit::textChanged, this, ready);

    if (username.isEmpty()) username_->setFocus();
    else password_->edit()->setFocus();
}

ServerSignInDialog::~ServerSignInDialog() {
    password_->clear();
}

QString ServerSignInDialog::username() const {
    return username_->text().trimmed();
}

QString ServerSignInDialog::takePassword() {
    return std::exchange(taken_, QString());
}

bool ServerSignInDialog::remember() const {
    return remember_->isChecked();
}
