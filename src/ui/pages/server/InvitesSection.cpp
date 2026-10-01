#include "InvitesSection.h"

#include "src/utils/DateTimeFormat.h"
#include "src/ui/pages/OverlayMessages.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

InvitesSection::InvitesSection(QWidget* parent) : QWidget(parent) {
    setObjectName("invitesSection");

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    auto* form = new QFormLayout;
    hours_ = new QSpinBox(this);
    hours_->setRange(1, 720);
    hours_->setValue(72);
    hours_->setSuffix(tr("label.hoursSuffix"));
    form->addRow(tr("label.inviteValidFor"), hours_);
    v->addLayout(form);

    create_ = new QPushButton(tr("dialog.invite.create.button"), this);
    create_->setProperty("class", "primary");
    v->addWidget(create_, 0, Qt::AlignLeft);
    connect(create_, &QPushButton::clicked, this, [this] {
        create_->setEnabled(false);
        emit requestInvite(hours_->value());
    });

    auto* codeRow = new QHBoxLayout;
    code_ = new QLineEdit(this);
    code_->setReadOnly(true);
    code_->setPlaceholderText(tr("placeholder.inviteCode"));
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    code_->setFont(mono);
    copy_ = new QPushButton(tr("button.copy"), this);
    copy_->setProperty("class", "secondary");
    copy_->setEnabled(false);
    connect(copy_, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(code_->text()); });
    codeRow->addWidget(code_, 1);
    codeRow->addWidget(copy_);
    v->addLayout(codeRow);

    expires_ = new QLabel(this);
    expires_->setObjectName("memberNote");
    v->addWidget(expires_);

    auto* note = new QLabel(tr("label.inviteSingleUse"), this);
    note->setObjectName("memberNote");
    note->setWordWrap(true);
    v->addWidget(note);
    v->addStretch(1);
}

void InvitesSection::onInviteCreated(const QString& code, const QString& expiresAt) {
    create_->setEnabled(true);
    code_->setText(code);
    code_->selectAll();
    code_->setFocus();
    copy_->setEnabled(true);
    const QDateTime when = QDateTime::fromString(expiresAt, Qt::ISODate);
    expires_->setText(when.isValid()
        ? tr("label.inviteExpires").arg(DateTimeFormat::instance().formatDate(when.toLocalTime().date()),
                                        DateTimeFormat::instance().formatTime(when.toLocalTime().time()))
        : QString());
}

void InvitesSection::onInviteFailed(const QString& error) {
    create_->setEnabled(true);
    synapsys::ui::showNotice(this, QMessageBox::Warning, tr("messageBox.inviteFailed.title"), error);
}
