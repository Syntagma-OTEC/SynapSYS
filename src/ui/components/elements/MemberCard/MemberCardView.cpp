#include "MemberCardView.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/utils/DateTimeFormat.h"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

#include <algorithm>

using namespace synapsys::model;

namespace {
    constexpr int kBannerHeight = 100;
    constexpr int kAvatar       = 72;
    constexpr int kPad          = 14;
    constexpr int kRadius       = 10;
}

MemberCardView::MemberCardView(synapsys::session::ClientSession* session, QWidget* parent)
    : QFrame(parent), session_(session)
{
    setObjectName("memberCard");
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_StyledBackground, true);
    setFixedWidth(kWidth);

    auto* v = new QVBoxLayout(this);
    // The banner and the avatar are painted; the text starts below the avatar.
    v->setContentsMargins(kPad, kBannerHeight + kAvatar / 2 + 8, kPad, kPad);
    v->setSpacing(6);

    name_ = new QLabel(this);
    name_->setObjectName("memberCardName");
    QFont nameFont = name_->font();
    nameFont.setPointSizeF(nameFont.pointSizeF() * 1.25);
    nameFont.setBold(true);
    name_->setFont(nameFont);
    v->addWidget(name_);

    pills_ = new QWidget(this);
    pills_->setObjectName("memberCardPills");
    auto* pillRow = new QHBoxLayout(pills_);
    pillRow->setContentsMargins(0, 0, 0, 0);
    pillRow->setSpacing(6);
    v->addWidget(pills_);

    bio_ = new QLabel(this);
    bio_->setObjectName("memberCardBio");
    bio_->setWordWrap(true);
    bio_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(bio_);

    since_ = new QLabel(this);
    since_->setObjectName("memberCardMeta");
    v->addWidget(since_);

    message_ = new QPushButton(tr("button.sendDirectMessage"), this);
    message_->setProperty("class", "primary");
    message_->setCursor(Qt::PointingHandCursor);
    v->addSpacing(4);
    v->addWidget(message_);
    connect(message_, &QPushButton::clicked, this, [this] {
        emit sendMessageRequested(QString::number(info_.userId), info_.username);
    });

    connect(session_, &synapsys::session::ClientSession::rolesChanged, this, [this] { if (isVisible()) rebuildPills(); });
}

QColor MemberCardView::roleColour() const {
    const bool owner = info_.roles.contains(kOwnerRoleId);
    int bestPosition = -1;
    QColor best;
    for (const RoleDef& r : session_->roles()) {
        if (r.color == 0) continue;
        if (!(info_.roles.contains(r.id) || (owner && r.isOwner()))) continue;
        if (r.position > bestPosition) { bestPosition = r.position; best = QColor::fromRgb(r.color); }
    }
    return best;
}

void MemberCardView::rebuildPills() {
    auto* row = static_cast<QHBoxLayout*>(pills_->layout());
    while (QLayoutItem* item = row->takeAt(0)) {
        delete item->widget();
        delete item;
    }

    QVector<RoleDef> held;
    for (const RoleDef& r : session_->roles())
        if (!r.isEveryone() && (info_.roles.contains(r.id) || (r.isOwner() && info_.roles.contains(kOwnerRoleId)))) held.append(r);
    std::sort(held.begin(), held.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    const QPalette pal = palette();
    for (const RoleDef& r : held) {
        const MemberItemDelegate::Pill pill = MemberItemDelegate::pillFor(r.color ? QColor::fromRgb(r.color) : QColor(), pal);
        auto* chip = new QLabel(r.name, pills_);
        chip->setStyleSheet(QStringLiteral("QLabel { background: rgba(%1,%2,%3,%4); color: %5; border-radius: 8px;"
                                           " padding: 1px 8px; font-weight: bold; font-size: 11px; }")
            .arg(pill.fill.red()).arg(pill.fill.green()).arg(pill.fill.blue()).arg(pill.fill.alpha())
            .arg(pill.text.name()));
        row->addWidget(chip);
    }
    row->addStretch(1);
    pills_->setVisible(!held.isEmpty());
}

void MemberCardView::refreshImages() {
    banner_ = bannerOverride_;
    if (banner_.isNull() && !info_.bannerHash.isEmpty()) {
        const QString stored = synapsys::utils::AvatarStore::instance().get(info_.bannerHash);
        if (!stored.isEmpty()) {
            // Through the one strict decoder, like every picture from the roster.
            const QImage decoded = AvatarCache::decodeUntrusted(QByteArray::fromBase64(stored.toLatin1()));
            if (!decoded.isNull()) banner_ = QPixmap::fromImage(decoded);
        }
    }
    update();
}

void MemberCardView::setInfo(const Info& info) {
    info_ = info;

    const QColor colour = roleColour();
    name_->setText(info_.username);
    name_->setStyleSheet(colour.isValid() ? QStringLiteral("color: %1;").arg(colour.name()) : QString());
    rebuildPills();

    setBio(info_.bio);
    since_->setText(info_.createdAt.isValid()
        ? tr("label.memberSince").arg(DateTimeFormat::instance().formatDate(info_.createdAt.toLocalTime().date()))
        : QString());
    since_->setVisible(info_.createdAt.isValid());

    updateMessageButton();
    refreshImages();
    adjustSize();
}

void MemberCardView::setBannerOverride(const QPixmap& banner) {
    bannerOverride_ = banner;
    refreshImages();
}

void MemberCardView::setAvatarOverride(const QPixmap& avatar) {
    avatarOverride_ = avatar;
    update();
}

void MemberCardView::setUsername(const QString& username) {
    info_.username = username;
    name_->setText(username);
    update();
}

void MemberCardView::setBio(const QString& bio) {
    info_.bio = bio;
    bio_->setText(bio);
    bio_->setVisible(!bio.isEmpty());
    adjustSize();
}

void MemberCardView::setMessageButtonEnabled(bool enabled) {
    messageButtonEnabled_ = enabled;
    updateMessageButton();
}

void MemberCardView::updateMessageButton() {
    // Nobody messages themselves, or someone who is banned.
    const bool self = static_cast<qint64>(info_.userId) == session_->user().userId();
    message_->setVisible(messageButtonEnabled_ && !self && !info_.banned && info_.userId != 0);
}

void MemberCardView::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    // The card itself: rounded, in the panel colour the theme gives it.
    QPainterPath card;
    card.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kRadius, kRadius);
    p.fillPath(card, palette().window());

    // The banner, clipped to the top corners: the image, or a band of the
    // role colour, or a hue from the name for someone with neither.
    p.save();
    p.setClipPath(card);
    const QRect bannerRect(0, 0, width(), kBannerHeight);
    if (!banner_.isNull()) {
        const QPixmap scaled = banner_.scaled(bannerRect.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawPixmap(bannerRect.topLeft() + QPoint((bannerRect.width() - scaled.width()) / 2, (bannerRect.height() - scaled.height()) / 2), scaled);
    } else {
        QColor band = roleColour();
        if (!band.isValid()) {
            static const QColor hues[] = { QColor(0x7f, 0x77, 0xdd), QColor(0x1d, 0x9e, 0x75), QColor(0xd8, 0x5a, 0x30),
                                           QColor(0xd4, 0x53, 0x7e), QColor(0x37, 0x8a, 0xdd), QColor(0xba, 0x75, 0x17) };
            band = hues[qHash(info_.username) % (sizeof(hues) / sizeof(hues[0]))];
        }
        p.fillRect(bannerRect, band.darker(115));
    }
    p.restore();

    // The avatar straddles the banner's bottom edge, ringed with the card colour.
    const QColor presence = info_.banned ? QColor(0xe2, 0x4b, 0x4a) : info_.online ? QColor(0x63, 0x99, 0x22) : QColor(0x88, 0x87, 0x80);
    const QRect avatarRect(kPad, kBannerHeight - kAvatar / 2, kAvatar, kAvatar);
    p.setPen(QPen(palette().window().color(), 4));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(avatarRect);
    if (avatarOverride_.isNull()) {
        p.drawPixmap(avatarRect, MemberItemDelegate::avatarFor(info_.username, info_.avatarBase64, kAvatar, presence, palette().window().color()));
    } else {
        // A picture chosen but not yet uploaded: clipped round, like the real one will be.
        p.save();
        QPainterPath clip;
        clip.addEllipse(avatarRect);
        p.setClipPath(clip);
        p.drawPixmap(avatarRect, avatarOverride_.scaled(avatarRect.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation));
        p.restore();
    }

    QPen border(palette().mid().color());
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawPath(card);

    QFrame::paintEvent(event);
}
