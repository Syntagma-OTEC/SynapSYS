/**
 * @file FriendAddDialog.cpp
 * @brief Implementation of FriendAddDialog.h.
 * @author SashexSRB
 */

#include "FriendAddDialog.h"

#include "FriendsWords.h"
#include "src/controllers/plexus/PlexusUi.h"
#include "src/ui/base/PlainText.h"

#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

using synapsys::controller::plexusui::To;

namespace {
    /** @return A wrapped plain label named @p name. */
    QLabel* words(const char* name, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }
}

FriendAddDialog::FriendAddDialog(const QString& homeName, const QStringList& linkedAliases, QWidget* parent)
    : PopupDialog(QStringLiteral("friendAddDialog"), tr("label.addFriendTitle"), true, parent), homeName_(homeName), linked_(linkedAliases) {
    QVBoxLayout* v = body();

    // Name: the field, 40 px, what it takes, and why a request did not go.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* fieldName = new QLabel(tr("label.addFriendName"), this);
    fieldName->setObjectName(QStringLiteral("popupFieldName"));
    field_ = new QLineEdit(this);
    field_->setObjectName(QStringLiteral("friendAddField"));
    field_->setMaxLength(synapsys::ui::friends::kAddressMax);
    field_->setPlaceholderText(tr("placeholder.addFriend"));
    fieldName->setBuddy(field_);
    hint_ = words("friendAddHint", this);
    // One call: a server name holding "%2" stays a name.
    hint_->setText(tr("label.addFriendHint").arg(homeName_.isEmpty() ? tr("label.thisServer") : homeName_));
    field->addWidget(fieldName);
    field->addWidget(field_);
    field->addWidget(hint_);
    field->addWidget(errorLabel("friendAddError"));
    v->addLayout(field);

    // What happens next, three points in a box.
    QFrame* box = notes({ QString(), QString(), QString() }, this);
    notes_ = box->findChildren<QLabel*>(QStringLiteral("popupNote"));
    for (QLabel* note : std::as_const(notes_)) note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    v->addWidget(box);

    // Cancel, and Send friend request.
    send_ = addButtons(tr("button.sendFriendRequest"));
    connect(send_, &QPushButton::clicked, this, [this] {
        if (busy() || !send_->isEnabled()) return;
        showError(QString());
        emit sendRequested(address());
    });

    connect(field_, &QLineEdit::textChanged, this, [this] {
        showError(QString());
        refresh();
    });
    connect(field_, &QLineEdit::returnPressed, send_, &QPushButton::click);
    refresh();
    field_->setFocus();
}

void FriendAddDialog::setAddress(const QString& who) {
    field_->setText(who.left(synapsys::ui::friends::kAddressMax));
}

QString FriendAddDialog::address() const {
    return field_->text().trimmed();
}

void FriendAddDialog::setBusy(bool busy) {
    PopupDialog::setBusy(busy);
    field_->setEnabled(!busy);
    refresh();
}

void FriendAddDialog::refresh() {
    const To to = synapsys::controller::plexusui::readTo(field_->text(), linked_, !linked_.isEmpty());

    // The notes name who and where once that is typed; one call each: names holding "%2" stay names.
    const QString who = to.kind == To::Kind::Local || to.kind == To::Kind::Remote ? to.name : QString();
    if (notes_.size() == 3) {
        notes_[0]->setText(who.isEmpty() ? tr("label.addFriendNoteSendAny") : tr("label.addFriendNoteSend").arg(who));
        if (to.kind == To::Kind::Remote) notes_[1]->setText(tr("label.addFriendNoteRemote").arg(to.alias, to.name));
        else notes_[1]->setText(tr("label.addFriendNotePin"));
        notes_[2]->setText(tr("label.addFriendNoteDevices"));
    }

    // A server not linked here is said at once; nothing goes until something readable is typed.
    if (to.kind == To::Kind::NotLinked && !busy()) {
        errorLabel()->setText(tr("label.addFriendNotLinked").arg(homeName_.isEmpty() ? tr("label.thisServer") : homeName_, to.alias));
        errorLabel()->show();
    }
    const bool can = to.kind == To::Kind::Local || to.kind == To::Kind::Remote || to.kind == To::Kind::ContactLink;
    send_->setEnabled(can && !busy());
    adjustSize();
}

QStringList FriendAddDialog::texts() const {
    QStringList out{ title()->text(), field_->text(), hint_->text() };
    if (!errorLabel()->isHidden()) out << errorLabel()->text();
    for (const QLabel* note : notes_) out << note->text();
    out << send_->text();
    return out;
}
