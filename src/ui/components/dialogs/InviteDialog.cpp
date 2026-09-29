#include "InviteDialog.h"

#include "src/utils/DateTimeFormat.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

InviteDialog::InviteDialog(QWidget* parent) : QDialog(parent) {
    setObjectName("inviteDialog");
    setWindowTitle(tr("dialog.invite.title"));
    setMinimumWidth(420);

    auto* v = new QVBoxLayout(this);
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
}

void InviteDialog::onInviteCreated(const QString& code, const QString& expiresAt) {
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

void InviteDialog::onInviteFailed(const QString& error) {
    create_->setEnabled(true);
    QMessageBox::warning(this, tr("messageBox.inviteFailed.title"), error);
}
