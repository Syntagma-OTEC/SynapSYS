/**
 * @file FriendAddDialog.cpp
 * @brief Implementation of FriendAddDialog.h.
 * @author SashexSRB
 */

#include "FriendAddDialog.h"

#include "FriendsWords.h"
#include "src/controllers/plexus/PlexusUi.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/dialogs/DevicePopupParts.h"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QVBoxLayout>

using synapsys::controller::plexusui::To;

namespace {
    /** @brief The board's 480 px pop-up: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 480 - 2 * 8 - 2;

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
    : QDialog(parent), homeName_(homeName), linked_(linkedAliases) {
    setObjectName(QStringLiteral("friendAddDialog"));
    setWindowTitle(tr("label.addFriendTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title, with the cross beside it.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    title_ = words("devicePopupTitle", this);
    title_->setText(windowTitle());
    auto* cross = new QPushButton(this);
    cross->setObjectName(QStringLiteral("devicePopupClose"));
    cross->setFixedSize(32, 32);
    cross->setIcon(synapsys::ui::themedIcon(u"close"));
    cross->setIconSize(QSize(16, 16));
    cross->setToolTip(tr("button.close"));
    cross->setAccessibleName(cross->toolTip());
    cross->setAutoDefault(false);
    connect(cross, &QPushButton::clicked, this, &QDialog::reject);
    head->addWidget(title_, 1);
    head->addWidget(cross, 0, Qt::AlignTop);
    v->addLayout(head);

    // Name: the field, 40 px, what it takes, and why a request did not go.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* fieldName = new QLabel(tr("label.addFriendName"), this);
    fieldName->setObjectName(QStringLiteral("devicePopupFieldName"));
    field_ = new QLineEdit(this);
    field_->setObjectName(QStringLiteral("friendAddField"));
    field_->setMaxLength(synapsys::ui::friends::kAddressMax);
    field_->setPlaceholderText(tr("placeholder.addFriend"));
    fieldName->setBuddy(field_);
    hint_ = words("friendAddHint", this);
    // One call: a server name holding "%2" stays a name.
    hint_->setText(tr("label.addFriendHint").arg(homeName_.isEmpty() ? tr("label.thisServer") : homeName_));
    error_ = words("friendAddError", this);
    error_->hide();
    field->addWidget(fieldName);
    field->addWidget(field_);
    field->addWidget(hint_);
    field->addWidget(error_);
    v->addLayout(field);

    // What happens next, three points in a box.
    QFrame* box = synapsys::ui::devicePopupNotes({ QString(), QString(), QString() }, this);
    notes_ = box->findChildren<QLabel*>(QStringLiteral("devicePopupNote"));
    for (QLabel* note : std::as_const(notes_)) note->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    v->addWidget(box);

    // Cancel, and Send friend request.
    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    actions->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    cancel->setAutoDefault(false);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    send_ = new QPushButton(tr("button.sendFriendRequest"), this);
    send_->setObjectName(QStringLiteral("devicePopupConfirm"));
    send_->setDefault(true);
    connect(send_, &QPushButton::clicked, this, [this] {
        if (busy_ || !send_->isEnabled()) return;
        showError(QString());
        emit sendRequested(address());
    });
    actions->addWidget(cancel);
    actions->addWidget(send_);
    v->addLayout(actions);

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

void FriendAddDialog::showError(const QString& text) {
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
    adjustSize();
}

void FriendAddDialog::setBusy(bool busy) {
    busy_ = busy;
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
    if (to.kind == To::Kind::NotLinked && !busy_) {
        error_->setText(tr("label.addFriendNotLinked").arg(homeName_.isEmpty() ? tr("label.thisServer") : homeName_, to.alias));
        error_->show();
    }
    const bool can = to.kind == To::Kind::Local || to.kind == To::Kind::Remote || to.kind == To::Kind::ContactLink;
    send_->setEnabled(can && !busy_);
    adjustSize();
}

QStringList FriendAddDialog::texts() const {
    QStringList out{ title_->text(), field_->text(), hint_->text() };
    if (!error_->isHidden()) out << error_->text();
    for (const QLabel* note : notes_) out << note->text();
    out << send_->text();
    return out;
}
