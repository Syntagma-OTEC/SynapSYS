/**
 * @file FriendPanel.cpp
 * @brief Implementation of FriendPanel.h.
 * @author SashexSRB
 */

#include "FriendPanel.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/Icons.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/Avatars.h"
#include "src/ui/base/rows/ServerIcon.h"
#include "src/media/AvatarCache.h"
#include "src/ui/base/widgets/ToggleSwitch.h"
#include "src/content/TextSanitize.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QVBoxLayout>

using synapsys::ui::friends::Reach;

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("FriendPanel", key);
    }

    /** @return A wrapped plain label named @p name. */
    QLabel* label(const char* name, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    /** @return A card of the board's: the raised surface, 10 px in, @p gap between its lines. */
    QFrame* card(QWidget* parent, QVBoxLayout*& lines, int gap) {
        auto* c = new QFrame(parent);
        c->setObjectName(QStringLiteral("friendPanelCard"));
        c->setAttribute(Qt::WA_StyledBackground, true);
        lines = new QVBoxLayout(c);
        lines->setContentsMargins(10, 10, 10, 10);
        lines->setSpacing(gap);
        return c;
    }

    /** @return The day a friendship began, as the board writes it ("2 Nov"), with the year when it is not this one. */
    QString dayOf(qint64 ms) {
        if (ms <= 0) return {};
        const QDate day = QDateTime::fromMSecsSinceEpoch(ms).date();
        const bool thisYear = day.year() == QDate::currentDate().year();
        return QLocale().toString(day, thisYear ? QStringLiteral("d MMM") : QStringLiteral("d MMM yyyy"));
    }
}

/**
 * @class FriendPicture
 * @brief A friend's picture, 64 px, with their server's badge (22 px, a 3 px ring of the panel, the board's -4 px).
 */
class FriendPicture : public QWidget {
public:
    explicit FriendPicture(QWidget* parent) : QWidget(parent) {
        setFixedSize(kSide + 4, kSide + 4);
        setAttribute(Qt::WA_TranslucentBackground, true);
        // A picture is decoded off the paint, then drawn again.
        connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { update(); });
    }

    void setPerson(const QString& name, const QString& alias, const synapsys::ui::friends::Look& look) {
        name_ = name;
        alias_ = alias;
        look_ = look;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const QRect box(0, 0, kSide, kSide);
        p.drawPixmap(box, synapsys::ui::avatar::of(name_, look_.picture, kSide, false, look_.pictureKey));
        if (alias_.isEmpty()) return;
        const QRectF badge(box.right() + 1 + 4 - kBadge, box.bottom() + 1 + 4 - kBadge, kBadge, kBadge);
        synapsys::ui::servericon::paint(&p, badge, synapsys::ui::servericon::linked(alias_), 6, synapsys::theme::ThemeColors::instance().color(QStringLiteral("bg-panel")), 3);
    }

private:
    static constexpr int kSide = 64;
    static constexpr int kBadge = 22;
    QString name_;
    QString alias_;
    synapsys::ui::friends::Look look_;
};

FriendPanel::FriendPanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("friendPanel"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // Its parts scroll when the window is low (800x480), so they never hold the window taller.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("friendPanelScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("friendPanelContent"));
    scroll->setWidget(content);
    outer->addWidget(scroll);

    // The board's panel: 16 px over and under, 14 px at the sides, 12 px between its parts.
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(14, 16, 14, 16);
    v->setSpacing(12);

    // The picture, 64 px with their server's badge (22 px); the name; the address and since when.
    picture_ = new FriendPicture(content);
    v->addWidget(picture_, 0, Qt::AlignLeft);
    auto* who = new QVBoxLayout;
    who->setSpacing(2);
    name_ = label("friendPanelName", content);
    address_ = label("friendPanelAddress", content);
    reach_ = label("friendPanelReach", content);
    who->addWidget(name_);
    who->addWidget(address_);
    who->addWidget(reach_);
    v->addLayout(who);

    // The nickname only this account sees: its words over a 32 px field.
    auto* nick = new QVBoxLayout;
    nick->setSpacing(4);
    nicknameLabel_ = label("friendPanelFieldName", content);
    nickname_ = new QLineEdit(content);
    nickname_->setObjectName(QStringLiteral("friendPanelNickname"));
    nickname_->setMaxLength(synapsys::ui::friends::kNicknameMax);
    nicknameLabel_->setBuddy(nickname_);
    nick->addWidget(nicknameLabel_);
    nick->addWidget(nickname_);
    v->addLayout(nick);
    connect(nickname_, &QLineEdit::editingFinished, this, &FriendPanel::commitNickname);

    // YOU SHARE: the hubs, one line each with the triquetra.
    QVBoxLayout* lines = nullptr;
    hubsCard_ = card(content, lines, 6);
    hubsHead_ = label("friendPanelHeading", hubsCard_);
    lines->addWidget(hubsHead_);
    hubsLines_ = new QVBoxLayout;
    hubsLines_->setContentsMargins(0, 0, 0, 0);
    hubsLines_->setSpacing(6);
    lines->addLayout(hubsLines_);
    v->addWidget(hubsCard_);

    // STATUS, for a linked server's friend: whether they share theirs, and the switch for one's own.
    statusCard_ = card(content, lines, 4);
    statusHead_ = label("friendPanelHeading", statusCard_);
    statusLine_ = label("friendPanelLine", statusCard_);
    lines->addWidget(statusHead_);
    lines->addWidget(statusLine_);
    auto* shareRow = new QHBoxLayout;
    shareRow->setContentsMargins(0, 4, 0, 0);
    shareRow->setSpacing(8);
    shareLabel_ = label("friendPanelShare", statusCard_);
    share_ = new ToggleSwitch(statusCard_);
    share_->setObjectName(QStringLiteral("friendPanelShareSwitch"));
    shareRow->addWidget(shareLabel_, 1);
    shareRow->addWidget(share_, 0, Qt::AlignVCenter);
    lines->addLayout(shareRow);
    statusNote_ = label("friendPanelNote", statusCard_);
    lines->addWidget(statusNote_);
    v->addWidget(statusCard_);
    connect(share_, &QAbstractButton::toggled, this, [this](bool on) { emit shareMyStatusChanged(friend_.fp, friend_.userId, on); });

    v->addStretch(1);

    // Compare safety words, Remove friend, and the block in the danger style; full width, 32 px each.
    auto button = [&](const char* name, const char* kind) {
        auto* b = new QPushButton(content);
        b->setObjectName(QLatin1String(name));
        b->setProperty("class", QLatin1String(kind));
        b->setCursor(Qt::PointingHandCursor);
        b->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        b->setAutoDefault(false);
        v->addWidget(b);
        return b;
    };
    compare_ = button("friendPanelCompare", "secondary");
    remove_ = button("friendPanelRemove", "secondary");
    block_ = button("friendPanelBlock", "destructive");
    connect(compare_, &QPushButton::clicked, this, [this] { emit compareClicked(friend_.fp, friend_.userId); });
    connect(remove_, &QPushButton::clicked, this, [this] { emit removeClicked(friend_.fp, friend_.userId); });
    connect(block_, &QPushButton::clicked, this, [this] { emit blockClicked(friend_.fp, friend_.userId); });

    // That no server knows the list.
    foot_ = label("friendPanelNote", content);
    v->addWidget(foot_);

    refresh();
}

void FriendPanel::setFriend(const Friend& f, const Look& look, const QStringList& hubs) {
    // A different friend: whatever was typed for the last one is handed on first.
    const QString key = f.key();
    if (key != key_ && !key_.isEmpty()) commitNickname();

    friend_ = f;
    look_ = look;
    hubs_ = hubs;
    key_ = key;

    // The field keeps what is being typed while the same friend is shown again.
    if (!nickname_->hasFocus() || nickname_->property("key").toString() != key_) {
        const QSignalBlocker quiet(nickname_);
        nickname_->setText(f.nickname);
        nickname_->setProperty("key", key_);
    }
    refresh();
}

void FriendPanel::commitNickname() {
    if (key_.isEmpty() || nickname_->property("key").toString() != key_) return;
    const QString cleaned = synapsys::text::displayName(nickname_->text().trimmed(), synapsys::ui::friends::kNicknameMax);
    if (cleaned == friend_.nickname) return;
    friend_.nickname = cleaned;
    emit nicknameChanged(friend_.fp, friend_.userId, cleaned);
}

void FriendPanel::refresh() {
    const bool local = synapsys::ui::friends::isLocal(friend_);
    const QString addr = synapsys::ui::friends::address(friend_);
    // The panel names them as they call themselves (the board's "Juno"); the nickname is in its field under it.
    const QString shown = look_.displayName.isEmpty() ? friend_.username : look_.displayName;
    // The name they are shown by; the address after it, and since when (one call: names stay names).
    picture_->setPerson(friend_.username.isEmpty() ? addr : friend_.username,
                        local ? QString() : (friend_.alias.isEmpty() ? QStringLiteral("?") : friend_.alias), look_);
    name_->setText(shown);
    const QString since = dayOf(friend_.since);
    address_->setText(since.isEmpty() ? addr : text("label.addressSince").arg(addr, since));
    address_->setToolTip(synapsys::ui::plainToolTip(address_->text()));

    // Out of reach: said under the address, in the warning color.
    reach_->setVisible(friend_.reach != Reach::Ok);
    if (friend_.reach != Reach::Ok) reach_->setText(synapsys::ui::friends::subLine(friend_));

    nicknameLabel_->setText(text("label.nickname"));
    nickname_->setAccessibleName(text("label.nickname"));
    nickname_->setPlaceholderText(friend_.username);

    // YOU SHARE: the hubs in common; a line when there are none.
    hubsHead_->setText(text("label.youShare"));
    while (QLayoutItem* item = hubsLines_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    const QColor hubInk = synapsys::theme::ThemeColors::instance().color(QStringLiteral("chip-on-text"));
    for (const QString& hub : std::as_const(hubs_)) {
        auto* line = new QWidget(hubsCard_);
        line->setObjectName(QStringLiteral("friendPanelHub"));
        auto* h = new QHBoxLayout(line);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(6);
        auto* icon = new QLabel(line);
        icon->setObjectName(QStringLiteral("friendPanelHubIcon"));
        icon->setFixedSize(13, 13);
        icon->setPixmap(synapsys::ui::iconPixmap(u"plexus", 13, hubInk, devicePixelRatioF()));
        auto* name = synapsys::ui::plainLabel(new QLabel(hub, line));
        name->setObjectName(QStringLiteral("friendPanelLine"));
        name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        name->setToolTip(synapsys::ui::plainToolTip(hub));
        h->addWidget(icon, 0, Qt::AlignVCenter);
        h->addWidget(name, 1);
        hubsLines_->addWidget(line);
    }
    if (hubs_.isEmpty()) hubsLines_->addWidget(label("friendPanelNote", hubsCard_));
    if (hubs_.isEmpty()) static_cast<QLabel*>(hubsLines_->itemAt(0)->widget())->setText(text("label.noHubs"));

    // STATUS: a linked server's friend only; the switch off while they cannot be reached.
    statusCard_->setVisible(!local);
    statusHead_->setText(text("label.status"));
    const QString& first = shown;
    statusLine_->setText(friend_.sharesStatus ? text("label.sharesWithYou").arg(first) : text("label.notSharedWithYou").arg(first));
    shareLabel_->setText(text("label.shareMyStatus").arg(first));
    share_->setAccessibleName(shareLabel_->text());
    {
        const QSignalBlocker quiet(share_);
        share_->setChecked(friend_.shareMyStatus);
    }
    share_->setEnabled(friend_.reach == Reach::Ok);
    statusNote_->setText(text("label.statusNote"));

    // The actions: none that cannot work for an account that is gone.
    compare_->setText(text("button.compareSafetyWords"));
    compare_->setVisible(friend_.reach != Reach::Gone);
    remove_->setText(text("button.removeFriend"));
    block_->setText(text("button.blockAddress").arg(addr));
    block_->setToolTip(synapsys::ui::plainToolTip(block_->text()));
    foot_->setText(text("label.sealedNote"));
}

QSize FriendPanel::sizeHint() const {
    return QSize(QFrame::sizeHint().width(), minimumSizeHint().height());
}

QStringList FriendPanel::texts() const {
    QStringList out{ name_->text(), address_->text() };
    if (!reach_->isHidden()) out << reach_->text();
    out << nicknameLabel_->text() << nickname_->text() << hubsHead_->text();
    for (int i = 0; i < hubsLines_->count(); ++i) {
        QWidget* w = hubsLines_->itemAt(i)->widget();
        if (auto* l = qobject_cast<QLabel*>(w)) out << l->text();
        else if (w)
            for (QLabel* l : w->findChildren<QLabel*>()) if (!l->text().isEmpty()) out << l->text();
    }
    if (!statusCard_->isHidden()) out << statusHead_->text() << statusLine_->text() << shareLabel_->text() << statusNote_->text();
    if (!compare_->isHidden()) out << compare_->text();
    out << remove_->text() << block_->text() << foot_->text();
    return out;
}

void FriendPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) refresh();
    QFrame::changeEvent(event);
}
