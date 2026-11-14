/**
 * @file NewMessageDialog.cpp
 * @brief Implementation of NewMessageDialog.h.
 * @author SashexSRB
 */

#include "NewMessageDialog.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/Icons.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/elements/FlowLayout/FlowLayout.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/components/elements/Plexus/RequestsView.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

using synapsys::controller::plexusui::To;

namespace {
    /** @brief The board's width of the pop-up's card: the overlay's 8 px padding and 1 px border on each side come off. */
    constexpr int kWidth = 500 - 2 * 8 - 2;

    /** @return A server's round badge, 18 px, as a chip's icon. */
    QIcon chipBadge(const QString& alias, qreal ratio) {
        QPixmap pm(QSize(18, 18) * ratio);
        pm.setDevicePixelRatio(ratio);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        synapsys::ui::plexus::paintBadge(&p, QRectF(0, 0, 18, 18), alias, 9);
        return QIcon(pm);
    }

    /** @return A muted icon beside a note. */
    QLabel* noteIcon(QStringView name, int size, QWidget* parent) {
        auto* icon = new QLabel(parent);
        icon->setPixmap(synapsys::ui::iconPixmap(name, size, synapsys::theme::ThemeColors::instance().color(QStringLiteral("text-muted")),
                                                 parent->devicePixelRatioF()));
        icon->setFixedSize(size, size + 2);
        icon->setAlignment(Qt::AlignHCenter | Qt::AlignBottom);
        return icon;
    }

    /** @return A wrapped plain label named @p name. */
    QLabel* words(const char* name, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }
}

NewMessageDialog::NewMessageDialog(const QString& homeName, const QStringList& linkedAliases, bool linkedKnown, QWidget* parent)
    : QDialog(parent), homeName_(homeName), linked_(linkedAliases), linkedKnown_(linkedKnown) {
    setObjectName(QStringLiteral("newMessageDialog"));
    setWindowTitle(tr("label.newMessageTitle"));
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 16, 16, 16);
    v->setSpacing(14);

    // The title, with the cross beside it.
    auto* head = new QHBoxLayout;
    head->setSpacing(12);
    auto* title = synapsys::ui::plainLabel(new QLabel(windowTitle(), this));
    title->setObjectName(QStringLiteral("devicePopupTitle"));
    title->setWordWrap(true);
    auto* cross = new QPushButton(this);
    cross->setObjectName(QStringLiteral("devicePopupClose"));
    cross->setFixedSize(32, 32);
    cross->setIcon(synapsys::ui::themedIcon(u"close"));
    cross->setIconSize(QSize(16, 16));
    cross->setToolTip(tr("button.close"));
    cross->setAccessibleName(cross->toolTip());
    cross->setAutoDefault(false);
    connect(cross, &QPushButton::clicked, this, &QDialog::reject);
    head->addWidget(title, 1);
    head->addWidget(cross, 0, Qt::AlignTop);
    v->addLayout(head);

    // To: the field, 40 px, and what it takes.
    auto* field = new QVBoxLayout;
    field->setSpacing(6);
    auto* toName = new QLabel(tr("label.to"), this);
    toName->setObjectName(QStringLiteral("devicePopupFieldName"));
    to_ = new QLineEdit(this);
    to_->setObjectName(QStringLiteral("newMessageTo"));
    to_->setMaxLength(400);
    to_->setPlaceholderText(tr("placeholder.to"));
    toName->setBuddy(to_);
    auto* hint = words("newMessageHint", this);
    // One call: a server name holding "%2" stays a name.
    hint->setText(tr("label.toHint").arg(homeName_));
    field->addWidget(toName);
    field->addWidget(to_);
    field->addWidget(hint);
    error_ = words("newMessageError", this);
    error_->hide();
    field->addWidget(error_);
    v->addLayout(field);

    // LINKED SERVERS: one chip each; clicking one puts @alias after the name.
    if (!linked_.isEmpty()) {
        auto* servers = new QVBoxLayout;
        servers->setSpacing(6);
        auto* heading = new QLabel(tr("label.linkedServers"), this);
        heading->setObjectName(QStringLiteral("newMessageHeading"));
        servers->addWidget(heading);
        auto* chips = new QWidget(this);
        chips->setObjectName(QStringLiteral("newMessageChips"));
        auto* flow = new FlowLayout(chips, 6);
        flow->setContentsMargins(0, 0, 0, 0);
        for (const QString& alias : std::as_const(linked_)) {
            auto* chip = new QPushButton(alias, chips);
            chip->setObjectName(QStringLiteral("newMessageChip"));
            chip->setIcon(chipBadge(alias, devicePixelRatioF()));
            chip->setIconSize(QSize(18, 18));
            chip->setCursor(Qt::PointingHandCursor);
            chip->setAutoDefault(false);
            chip->setProperty("alias", alias);
            connect(chip, &QPushButton::clicked, this, [this, alias] { pickServer(alias); });
            flow->addWidget(chip);
            chips_.append(chip);
        }
        servers->addWidget(chips);
        v->addLayout(servers);
    }

    // Someone on a linked server: their address, and that their server never says whether the name exists.
    identity_ = new QFrame(this);
    identity_->setObjectName(QStringLiteral("newMessageIdentity"));
    identity_->setAttribute(Qt::WA_StyledBackground, true);
    auto* card = new QHBoxLayout(identity_);
    card->setContentsMargins(12, 12, 12, 12);
    card->setSpacing(12);
    picture_ = new PersonPicture(40, 16, QStringLiteral("bg-elevated"), identity_);
    card->addWidget(picture_, 0, Qt::AlignVCenter);
    auto* lines = new QVBoxLayout;
    lines->setSpacing(2);
    address_ = words("newMessageAddress", identity_);
    identityNote_ = words("newMessageIdentityNote", identity_);
    lines->addWidget(address_);
    lines->addWidget(identityNote_);
    card->addLayout(lines, 1);
    v->addWidget(identity_);

    // Their first message arrives as a request.
    requestNote_ = new QFrame(this);
    requestNote_->setObjectName(QStringLiteral("newMessageRequestNote"));
    requestNote_->setAttribute(Qt::WA_StyledBackground, true);
    auto* request = new QHBoxLayout(requestNote_);
    request->setContentsMargins(12, 12, 12, 12);
    request->setSpacing(10);
    request->addWidget(noteIcon(u"mail", 16, requestNote_), 0, Qt::AlignTop);
    requestText_ = words("newMessageRequestText", requestNote_);
    request->addWidget(requestText_, 1);
    v->addWidget(requestNote_);

    // A contact link skips the lookup.
    auto* linkRow = new QHBoxLayout;
    linkRow->setSpacing(8);
    linkRow->addWidget(noteIcon(u"link", 14, this), 0, Qt::AlignTop);
    auto* linkNote = words("newMessageLinkNote", this);
    linkNote->setText(tr("label.contactLinkNote"));
    linkRow->addWidget(linkNote, 1);
    v->addLayout(linkRow);

    // Cancel, and Write to <name>.
    auto* actions = new QHBoxLayout;
    actions->setSpacing(8);
    actions->addStretch(1);
    auto* cancel = new QPushButton(tr("button.cancel"), this);
    cancel->setProperty("class", "secondary");
    cancel->setAutoDefault(false);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    write_ = new QPushButton(this);
    write_->setObjectName(QStringLiteral("devicePopupConfirm"));
    write_->setDefault(true);
    connect(write_, &QPushButton::clicked, this, &NewMessageDialog::write);
    actions->addWidget(cancel);
    actions->addWidget(write_);
    v->addLayout(actions);

    connect(to_, &QLineEdit::textChanged, this, &NewMessageDialog::refresh);
    connect(to_, &QLineEdit::returnPressed, this, &NewMessageDialog::write);
    refresh();
    to_->setFocus();
}

void NewMessageDialog::refresh() {
    reading_ = synapsys::controller::plexusui::readTo(to_->text(), linked_, linkedKnown_);

    // A server picked before any name ("@kestrel", the cursor before it): nothing to write to until a name is typed.
    const QString typed = to_->text().trimmed();
    if (!chipAlias_.isEmpty() && typed.compare(QLatin1Char('@') + chipAlias_, Qt::CaseInsensitive) == 0) reading_ = To{ To::Kind::Empty, {}, chipAlias_ };
    const bool remote = reading_.kind == To::Kind::Remote;

    // The chip of the server typed, marked.
    for (QPushButton* chip : std::as_const(chips_)) {
        const bool on = (remote || reading_.kind == To::Kind::NotLinked || reading_.kind == To::Kind::Empty)
                        && !reading_.alias.isEmpty() && chip->property("alias").toString() == reading_.alias;
        if (chip->property("on").toBool() == on) continue;
        chip->setProperty("on", on);
        chip->style()->unpolish(chip);
        chip->style()->polish(chip);
    }

    // One call each: names holding "%2" stay names.
    identity_->setVisible(remote);
    requestNote_->setVisible(remote);
    if (remote) {
        const QString address = synapsys::network::peer::shown(reading_.name, QString(), reading_.alias);
        picture_->setPerson(reading_.name.toLower(), reading_.alias);
        address_->setText(address);
        identityNote_->setText(tr("label.identityNote").arg(reading_.alias, reading_.name));
        requestText_->setText(tr("label.requestNote").arg(reading_.name));
    }

    // A contact link whose server part names no server here (17g-3b): the same line, under the link's label.
    const QString linkLabel = reading_.kind == To::Kind::ContactLink && linkCheck_ ? linkCheck_(typed) : QString();
    const bool notLinked = reading_.kind == To::Kind::NotLinked || !linkLabel.isEmpty();
    error_->setVisible(notLinked);
    if (notLinked) error_->setText(tr("label.notLinked").arg(homeName_, linkLabel.isEmpty() ? reading_.alias : linkLabel));

    const bool can = remote || reading_.kind == To::Kind::Local || (reading_.kind == To::Kind::ContactLink && linkLabel.isEmpty());
    write_->setEnabled(can);
    write_->setText(reading_.kind == To::Kind::ContactLink ? tr("button.openContactLink")
                  : remote || reading_.kind == To::Kind::Local ? tr("button.writeTo").arg(reading_.name)
                                                               : tr("button.write"));
    adjustSize();
}

void NewMessageDialog::write() {
    if (!write_->isEnabled()) return;
    const To to = reading_;
    const QString typed = to_->text().trimmed();
    accept();

    // Handed on after the pop-up closed: what opens next takes its place.
    switch (to.kind) {
        case To::Kind::Local:       emit writeLocal(to.name); break;
        case To::Kind::Remote:      emit writeRemote(to.name, to.alias); break;
        case To::Kind::ContactLink: emit openLink(typed); break;
        default: break;
    }
}

void NewMessageDialog::pickServer(const QString& alias) {
    // After the name typed, in place of a server typed already; on its own while nothing is typed.
    QString text = to_->text().trimmed();
    const int at = text.indexOf(QLatin1Char('@'));
    if (at > 0) text = text.left(at);
    else if (at == 0) text = text.mid(1);
    chipAlias_ = alias;
    to_->setText(text + QLatin1Char('@') + alias);
    to_->setFocus();
    to_->setCursorPosition(text.isEmpty() ? 0 : int(to_->text().size()));
}
