#include "ServerSignInDialog.h"

#include "src/ui/base/PlainText.h"
#include "src/shared/UsernamePolicy.h"
#include "src/ui/base/dialogs/SecretField.h"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <utility>

ServerSignInDialog::ServerSignInDialog(Reason reason, const QString& server, const QString& address, const QString& other,
                                       const QString& username, QWidget* parent)
    // One call each: a server named "%2" must not take the other's place.
    : PopupDialog(QStringLiteral("serverSignInDialog"), tr("label.signInTo").arg(server), false, parent) {
    QVBoxLayout* v = body();
    addText(reason == Reason::Switch ? tr("label.signInStillOn").arg(address, other) : tr("label.signInAfterFailed").arg(other, server));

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

    confirm_ = addButtons(reason == Reason::Switch ? tr("button.signInAndSwitch") : tr("button.signIn"));
    confirm_->setEnabled(false);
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
