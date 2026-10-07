#include "DeleteAccountDialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStyle>
#include <QStyleOptionButton>
#include <QVBoxLayout>

namespace {
    QLabel* note(const QString& text, QWidget* parent) {
        auto* l = new QLabel(text, parent);
        l->setObjectName("memberNote");
        l->setWordWrap(true);
        return l;
    }

    /** @brief A checkbox with its note beneath it, lined up with its text. */
    QLabel* addOption(QVBoxLayout* into, QCheckBox* box, const QString& noteText, QWidget* parent) {
        auto* option = new QVBoxLayout;
        option->setSpacing(2);
        option->addWidget(box);

        QLabel* l = note(noteText, parent);
        QStyleOptionButton opt;
        opt.initFrom(box);
        const int indent = box->style()->subElementRect(QStyle::SE_CheckBoxContents, &opt, box).left();
        l->setContentsMargins(indent, 0, 0, 0);
        option->addWidget(l);
        into->addLayout(option);
        return l;
    }
}

DeleteAccountDialog::DeleteAccountDialog(QWidget* parent) : QDialog(parent) {
    setObjectName("deleteAccountDialog");
    setWindowTitle(tr("dialog.deleteAccount.title"));
    setMinimumWidth(480);

    auto* v = new QVBoxLayout(this);
    v->setSpacing(10);

    auto* warning = new QLabel(tr("label.deleteAccountWarning"), this);
    warning->setWordWrap(true);
    v->addWidget(warning);
    v->addSpacing(4);

    messages_ = new QCheckBox(tr("label.deleteAccountMessages"), this);
    addOption(v, messages_, tr("label.deleteAccountMessagesNote"), this);

    metadata_ = new QCheckBox(tr("label.deleteAccountMetadata"), this);
    metadataNote_ = addOption(v, metadata_, QString(), this);
    v->addSpacing(4);

    auto* passwordBlock = new QVBoxLayout;
    passwordBlock->setSpacing(4);
    passwordBlock->addWidget(new QLabel(tr("label.deleteAccountPassword"), this));
    password_ = new QLineEdit(this);
    password_->setEchoMode(QLineEdit::Password);
    passwordBlock->addWidget(password_);
    v->addLayout(passwordBlock);

    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);

    auto* cancel = new QPushButton(tr("label.cancelButton"), this);
    cancel->setProperty("class", "secondary");
    delete_ = new QPushButton(tr("dialog.deleteAccount.confirm.button"), this);
    delete_->setProperty("class", "destructive");
    delete_->setEnabled(false);

    // Not the default: Enter in the password field must not delete anything.
    cancel->setDefault(true);
    buttons->addWidget(cancel);
    buttons->addWidget(delete_);
    v->addSpacing(6);
    v->addLayout(buttons);

    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(delete_, &QPushButton::clicked, this, &QDialog::accept);
    connect(password_, &QLineEdit::textChanged, this, [this](const QString& text) {
        delete_->setEnabled(!text.trimmed().isEmpty());
    });

    connect(messages_, &QCheckBox::toggled, this, &DeleteAccountDialog::refreshNotes);
    connect(metadata_, &QCheckBox::toggled, this, &DeleteAccountDialog::refreshNotes);

    refreshNotes();

    password_->setFocus();
}

void DeleteAccountDialog::refreshNotes() {
    // What "metadata" is depends on what happens to the messages. Spelled
    // out per case, so lupdate sees every string.
    QString text;
    if (messages_->isChecked())
        text = metadata_->isChecked() ? tr("label.deleteAccountMetadataNoteRemovedNone")
                                      : tr("label.deleteAccountMetadataNoteRemovedKept");
    else
        text = metadata_->isChecked() ? tr("label.deleteAccountMetadataNoteKeptNone")
                                      : tr("label.deleteAccountMetadataNoteKeptKept");

    metadataNote_->setText(text);
}

QString DeleteAccountDialog::password() const { return password_->text(); }

bool DeleteAccountDialog::removeMessages() const { return messages_->isChecked(); }

bool DeleteAccountDialog::removeMetadata() const { return metadata_->isChecked(); }
