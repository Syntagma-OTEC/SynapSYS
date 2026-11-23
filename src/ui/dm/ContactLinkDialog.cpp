#include "ContactLinkDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"

#include <QCoreApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 460 - 2 * 8 - 2;

    /** @brief The person's picture in the row (board OpenContactLink). */
    constexpr int kAvatar = 40;
}

ContactLinkDialog::ContactLinkDialog(const QString& username, const QString& host, QWidget* parent)
    : QDialog(parent), username_(username), host_(host) {
    setObjectName(QStringLiteral("contactLinkDialog"));
    setFixedWidth(kWidth);

    layout_ = new QVBoxLayout(this);
    layout_->setContentsMargins(16, 16, 16, 16);
    layout_->setSpacing(14);

    // The title, with the warning shield before it when something is wrong.
    auto* head = new QHBoxLayout;
    head->setSpacing(10);
    titleIcon_ = new QLabel(this);
    titleIcon_->setObjectName(QStringLiteral("contactLinkTitleIcon"));
    titleIcon_->setFixedSize(20, 20);
    titleIcon_->hide();
    title_ = synapsys::ui::plainLabel(new QLabel(this));
    title_->setObjectName(QStringLiteral("devicePopupTitle"));
    title_->setWordWrap(true);
    head->addWidget(titleIcon_, 0, Qt::AlignVCenter);
    head->addWidget(title_, 1);
    layout_->addLayout(head);

    // The person: picture, name, where, and whether their keys match the link.
    person_ = new QFrame(this);
    person_->setObjectName(QStringLiteral("contactPerson"));
    auto* row = new QHBoxLayout(person_);
    row->setContentsMargins(12, 12, 12, 12);
    row->setSpacing(12);
    avatar_ = new QLabel(person_);
    avatar_->setObjectName(QStringLiteral("contactPersonAvatar"));
    avatar_->setFixedSize(kAvatar, kAvatar);
    auto* names = new QVBoxLayout;
    names->setSpacing(2);
    name_ = synapsys::ui::plainLabel(new QLabel(username_, person_));
    name_->setObjectName(QStringLiteral("contactPersonName"));
    where_ = synapsys::ui::plainLabel(new QLabel(tr("label.contactOnServer").arg(host_), person_));
    where_->setObjectName(QStringLiteral("contactPersonWhere"));
    for (QLabel* l : { name_, where_ }) {
        l->setMinimumWidth(0);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    }
    names->addWidget(name_);
    names->addWidget(where_);
    auto* badge = new QHBoxLayout;
    badge->setSpacing(4);
    badgeIcon_ = new QLabel(person_);
    badgeIcon_->setObjectName(QStringLiteral("contactBadgeIcon"));
    badgeIcon_->setFixedSize(13, 13);
    badge_ = synapsys::ui::plainLabel(new QLabel(person_));
    badge_->setObjectName(QStringLiteral("contactBadge"));
    badge->addWidget(badgeIcon_, 0, Qt::AlignVCenter);
    badge->addWidget(badge_);
    row->addWidget(avatar_, 0, Qt::AlignVCenter);
    row->addLayout(names, 1);
    row->addLayout(badge);
    layout_->addWidget(person_);

    text_ = synapsys::ui::plainLabel(new QLabel(this));
    text_->setObjectName(QStringLiteral("devicePopupText"));
    text_->setWordWrap(true);
    layout_->addWidget(text_);

    // What to do about a mismatch, in a box of its own.
    notes_ = new QFrame(this);
    notes_->setObjectName(QStringLiteral("devicePopupNotes"));
    auto* notes = new QVBoxLayout(notes_);
    notes->setContentsMargins(12, 12, 12, 12);
    notes->setSpacing(6);
    for (int i = 0; i < 2; ++i) {
        auto* line = synapsys::ui::plainLabel(new QLabel(notes_));
        line->setObjectName(QStringLiteral("devicePopupNote"));
        line->setWordWrap(true);
        notes->addWidget(line);
    }
    layout_->addWidget(notes_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    cancel_ = new QPushButton(this);
    cancel_->setProperty("class", "secondary");
    cancel_->setAutoDefault(false);
    send_ = new QPushButton(tr("button.sendMessageRequest"), this);
    send_->setObjectName(QStringLiteral("devicePopupConfirm"));
    buttons->addWidget(cancel_);
    buttons->addWidget(send_);
    layout_->addLayout(buttons);

    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(send_, &QPushButton::clicked, this, [this] {
        if (state_ != State::Match) return;
        emit sendRequested();
        accept();
    });

    setState(State::Checking);
}

void ContactLinkDialog::setState(State state, const QString& avatarBase64) {
    state_ = state;
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const qreal ratio = devicePixelRatioF();

    // One call each: a name holding "%2" stays a name.
    const bool danger = state == State::KeyMismatch || state == State::SavedKeyDiffers || state == State::ServerMismatch;
    const bool person = state == State::Checking || state == State::Match;
    QString title = tr("label.messagePersonTitle").arg(username_);
    QString text;
    QStringList notes;
    switch (state) {
        case State::Checking:
            text = tr("label.contactChecking").arg(username_);
            break;
        case State::Match:
            text = tr("label.contactKeysMatch").arg(username_);
            break;
        case State::KeyMismatch:
            title = tr("label.contactNotThePerson").arg(username_);
            text = tr("label.contactKeyMismatch");
            notes = { tr("label.contactAskFreshLink").arg(username_), tr("label.contactStartedOver").arg(username_) };
            break;
        case State::SavedKeyDiffers:
            title = tr("label.contactSavedKeyDiffersTitle").arg(username_);
            text = tr("label.contactSavedKeyDiffers").arg(username_);
            notes = { tr("label.contactCompareWords").arg(username_), tr("label.contactSavedKeyStartedOver").arg(username_) };
            break;
        case State::ServerMismatch:
            title = tr("label.contactNotTheServer");
            text = tr("label.contactServerMismatch").arg(host_);
            notes = { tr("label.contactAskFreshLink").arg(username_), tr("label.contactServerNewKey") };
            break;
        case State::OtherServer:
            text = tr("label.contactOtherServer").arg(username_, host_);
            break;
        case State::NoSuchUser:
            text = tr("label.contactNoSuchUser").arg(username_, host_);
            break;
        case State::OwnLink:
            title = tr("label.contactOwnLinkTitle");
            text = tr("label.contactOwnLink");
            break;
        case State::Failed:
            text = tr("label.contactFetchFailed").arg(username_);
            break;
        case State::NotLinked:
            // The board's words (PlexusNewDM); the label is only the link's hint of a name.
            title = tr("label.contactNotLinkedTitle");
            text = tr("label.contactNotLinked").arg(home_.isEmpty() ? tr("label.thisServer") : home_, host_);
            break;
        case State::NoKeys:
            text = tr("label.contactNoKeys").arg(host_, username_);
            break;
    }
    setWindowTitle(title);
    title_->setText(title);
    text_->setText(text);

    titleIcon_->setVisible(danger);
    if (danger) titleIcon_->setPixmap(synapsys::ui::iconPixmap(u"shield-alert", 20, colors.color(QStringLiteral("danger")), ratio));

    person_->setVisible(person);
    if (person) {
        avatar_->setPixmap(synapsys::ui::avatar::of(username_, avatarBase64, kAvatar));
        const bool match = state == State::Match;
        badge_->setText(match ? tr("label.keysMatchLink") : tr("label.keysChecking"));
        badge_->setProperty("match", match);
        badge_->style()->unpolish(badge_);
        badge_->style()->polish(badge_);
        badgeIcon_->setPixmap(synapsys::ui::iconPixmap(match ? u"shield-check" : u"shield", 13,
                                                       colors.color(match ? QStringLiteral("success-text") : QStringLiteral("text-muted")), ratio));
    }

    notes_->setVisible(!notes.isEmpty());
    const QList<QLabel*> lines = notes_->findChildren<QLabel*>(QStringLiteral("devicePopupNote"));
    for (int i = 0; i < lines.size(); ++i) lines.at(i)->setText(i < notes.size() ? notes.at(i) : QString());

    // Cancel and Send while it may still go on; Close once there is nothing to send.
    send_->setVisible(person);
    send_->setEnabled(state == State::Match);
    cancel_->setText(person ? tr("button.cancel") : tr("button.close"));
    if (state == State::Match) send_->setFocus();

    markDanger();
    updateGeometry();
    adjustSize();
}

void ContactLinkDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    markDanger();
}

void ContactLinkDialog::markDanger() {
    // The card the overlay put this in takes the red border of a mismatch (board OpenContactLink).
    const bool danger = state_ == State::KeyMismatch || state_ == State::SavedKeyDiffers || state_ == State::ServerMismatch;
    for (QWidget* up = parentWidget(); up; up = up->parentWidget()) {
        if (up->objectName() != QLatin1String("overlayCard")) continue;
        if (up->property("danger").toBool() != danger) {
            up->setProperty("danger", danger);
            up->style()->unpolish(up);
            up->style()->polish(up);
        }
        break;
    }
}
