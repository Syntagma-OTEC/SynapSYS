#include "LockPage.h"
#include "src/ui/base/Avatars.h"

#include "src/ui/base/PlainText.h"
#include "src/crypto/SecretWipe.h"
#include "src/ui/base/dialogs/SecretField.h"
#include "src/ui/base/panels/StepCard.h"

#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
    constexpr int kCardWidth = 400;
    constexpr int kAvatar = 64;

}

LockPage::LockPage(synapsys::ui::Scope scope, const QString& username, const QString& serverName, QWidget* parent)
    : GlowStagePage(pageKey(), scope, parent) {
    // Closed only by the password, or by signing out.
    stageLayout()->setContentsMargins(16, 24, 16, 24);

    // The card: who is signed in where, then the password; as tall as its wrapped lines need.
    auto* card = new synapsys::ui::StepCard(kCardWidth, kCardWidth, stage());
    card->setObjectName("loginCard");
    card->setFixedWidth(kCardWidth);
    card_ = card;
    auto* v = new QVBoxLayout(card);
    v->setContentsMargins(36, 32, 36, 32);
    v->setSpacing(16);

    auto* who = new QVBoxLayout;
    who->setSpacing(10);
    auto* avatar = new QLabel(card);
    avatar->setFixedSize(kAvatar, kAvatar);
    avatar->setPixmap(synapsys::ui::avatar::initials(username, kAvatar, devicePixelRatioF()));
    auto* title = new QLabel(tr("label.welcomeBack"), card);
    title->setObjectName("lockTitle");
    auto* where = synapsys::ui::plainLabel(new QLabel(tr("label.accountOn").arg(username, serverName), card));
    where->setObjectName("loginSubtitle");
    where->setWordWrap(true);
    where->setAlignment(Qt::AlignCenter);
    who->addWidget(avatar, 0, Qt::AlignHCenter);
    who->addWidget(title, 0, Qt::AlignHCenter);
    who->addWidget(where);
    v->addLayout(who);

    password_ = new synapsys::ui::SecretField(tr("label.password"), card, synapsys::ui::SecretField::Look::Page);
    v->addWidget(password_);

    error_ = new QLabel(card);
    error_->setObjectName("stepError");
    error_->setWordWrap(true);
    error_->setTextFormat(Qt::PlainText);
    error_->hide();
    v->addWidget(error_);

    unlock_ = new QPushButton(tr("button.unlock"), card);
    unlock_->setObjectName("loginPrimary");
    unlock_->setProperty("class", "primary");
    unlock_->setDefault(true);
    v->addWidget(unlock_);

    signOut_ = new QPushButton(tr("button.signOutInstead"), card);
    signOut_->setProperty("class", "link");
    signOut_->setCursor(Qt::PointingHandCursor);
    // A link has no least height of its own: kept whole, so a short window scrolls the card instead.
    signOut_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    v->addWidget(signOut_, 0, Qt::AlignHCenter);

    stageLayout()->addStretch(1);
    stageLayout()->addWidget(card, 0, Qt::AlignHCenter);
    stageLayout()->addStretch(1);

    connect(unlock_, &QPushButton::clicked, this, &LockPage::submit);
    connect(password_->edit(), &QLineEdit::returnPressed, this, &LockPage::submit);
    connect(signOut_, &QPushButton::clicked, this, &LockPage::signOutRequested);
}

QWidget* LockPage::initialFocus() {
    return password_->edit();
}

void LockPage::setBusy(bool busy, const QString& error) {
    password_->setEnabled(!busy);
    unlock_->setEnabled(!busy);
    signOut_->setEnabled(!busy);

    error_->setText(error);
    error_->setVisible(!error.isEmpty());
    if (!busy) password_->edit()->setFocus(Qt::OtherFocusReason);
}

void LockPage::submit() {
    if (!password_->isEnabled() || password_->text().isEmpty()) return;

    // Out of the field before anything else: nothing is left in it to read.
    QString password = password_->text();
    password_->clear();
    setBusy(true);
    emit unlockRequested(password);
    synapsys::crypto::wipeShared(password);
}
