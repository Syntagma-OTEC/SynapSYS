#include "DeleteAccountDialog.h"

#include <QCheckBox>
#include <QLabel>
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

DeleteAccountDialog::DeleteAccountDialog(QWidget* parent)
    : PasswordConfirmDialog(QStringLiteral("deleteAccountDialog"), tr("dialog.deleteAccount.title"), tr("label.deleteAccountWarning"),
                            tr("label.deleteAccountPassword"), tr("dialog.deleteAccount.confirm.button"), true, parent) {
    messages_ = new QCheckBox(tr("label.deleteAccountMessages"), this);
    addOption(parts(), messages_, tr("label.deleteAccountMessagesNote"), this);

    metadata_ = new QCheckBox(tr("label.deleteAccountMetadata"), this);
    metadataNote_ = addOption(parts(), metadata_, QString(), this);

    connect(messages_, &QCheckBox::toggled, this, &DeleteAccountDialog::refreshNotes);
    connect(metadata_, &QCheckBox::toggled, this, &DeleteAccountDialog::refreshNotes);
    refreshNotes();
}

void DeleteAccountDialog::submit(const QString& password) {
    emit confirmed(password, messages_->isChecked(), metadata_->isChecked());
    finish();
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
