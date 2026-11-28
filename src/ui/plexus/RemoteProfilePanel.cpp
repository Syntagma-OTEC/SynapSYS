/**
 * @file RemoteProfilePanel.cpp
 * @brief Implementation of RemoteProfilePanel.h.
 * @author SashexSRB
 */

#include "RemoteProfilePanel.h"

#include "src/theme/ThemeColors.h"
#include "src/theme/WallpaperSurface.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/base/Style.h"
#include "src/ui/base/rows/PersonPicture.h"
#include "src/ui/base/Avatars.h"
#include "src/media/AvatarCache.h"
#include "src/store/AvatarStore.h"

#include <QCoreApplication>
#include <QEvent>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("RemoteProfilePanel", key);
    }

    /** @return A wrapped plain label named @p name. */
    QLabel* label(const char* name, QWidget* parent) {
        auto* l = synapsys::ui::plainLabel(new QLabel(parent));
        l->setObjectName(QLatin1String(name));
        l->setWordWrap(true);
        l->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        return l;
    }

    /** @brief The head as a member card's: banner, picture over its edge on a ring, the status bubble beside it. */
    constexpr int kBanner = 100;
    constexpr int kAvatar = 80;
    constexpr int kRing   = 6;
    constexpr int kPad    = 14;
    constexpr int kBubbleX = kPad + kAvatar + 14;
}

/** @brief The panel's head: their banner (or a band of their color) across its top, their picture and status under it. */
class RemoteProfilePanel::BannerStrip : public QWidget {
public:
    explicit BannerStrip(QWidget* parent)
        : QWidget(parent), picture(new synapsys::ui::PersonPicture(kAvatar, 26, QStringLiteral("bg-panel"), this)),
          status(new synapsys::ui::StatusBubble(this)) {
        picture->move(kPad, kBanner - kAvatar / 2);
        place();
    }

    void setBanner(const QPixmap& banner, const QColor& band) {
        banner_ = banner;
        band_ = band;
        update();
    }

    void setStatus(const QString& text) {
        text_ = text;
        place();
    }

    bool bare() const { return banner_.isNull(); }

    synapsys::ui::PersonPicture* const picture;
    synapsys::ui::StatusBubble* const status;

protected:
    void resizeEvent(QResizeEvent*) override { place(); }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor surface = synapsys::theme::ThemeColors::instance().surface(QStringLiteral("bg-panel"));
        // Square at its foot, rounded under the panel's corners (7: inside its 1 px border); the ring cut into it only.
        QPainterPath round;
        round.addRoundedRect(QRectF(0, 0, width(), kBanner + 8), 7, 7);
        p.save();
        p.setClipPath(round);
        synapsys::ui::avatar::paintBanner(&p, QRect(0, 0, width(), kBanner), banner_, band_);
        p.setClipRect(QRect(0, 0, width(), kBanner), Qt::IntersectClip);
        p.setPen(Qt::NoPen);
        p.setBrush(surface);
        p.drawEllipse(QRect(picture->pos(), QSize(kAvatar, kAvatar)).adjusted(-kRing, -kRing, kRing, kRing));
        p.restore();
        status->paintBehind(&p, surface);
    }

private:
    /** @brief The bubble just under the banner, level with the picture's upper half; the head as tall as both, badge included. */
    void place() {
        const QRect bubble = status->place(text_, QPoint(kBubbleX, kBanner + 6), width() - kPad - kBubbleX);
        setFixedHeight(std::max(picture->geometry().bottom(), bubble.bottom()) + 1);
        update();
    }

    QPixmap banner_;
    QColor band_;
    QString text_;
};

RemoteProfilePanel::RemoteProfilePanel(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("remoteProfile"));
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);

    // Its parts scroll when the window is low (800x480 with the panel open), so they never hold the window taller.
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto* scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("remoteProfileScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("remoteProfileContent"));
    scroll->setWidget(content);
    outer->addWidget(scroll);

    // The head across the whole top; under it 14 px at the sides, 16 px at the foot, 12 px between the parts.
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, 0, 16);
    column->setSpacing(12);
    banner_ = new BannerStrip(content);
    banner_->setObjectName(QStringLiteral("remoteProfileBanner"));
    column->addWidget(banner_);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { if (!bannerHash_.isEmpty() && banner_->bare()) refresh(); });
    auto* v = new QVBoxLayout;
    v->setContentsMargins(kPad, 0, kPad, 0);
    v->setSpacing(12);
    column->addLayout(v, 1);

    auto* who = new QVBoxLayout;
    who->setSpacing(2);
    nameLabel_ = label("remoteProfileName", this);
    addressLabel_ = label("remoteProfileAddress", this);
    linkedLabel_ = label("remoteProfileAddress", this);
    who->addWidget(nameLabel_);
    who->addWidget(addressLabel_);
    who->addWidget(linkedLabel_);
    v->addLayout(who);
    bioLabel_ = label("remoteProfileBio", this);
    v->addWidget(bioLabel_);

    // SAFETY WORDS: compared or not.
    auto* words = new QFrame(this);
    words->setObjectName(QStringLiteral("remoteProfileCard"));
    words->setAttribute(Qt::WA_StyledBackground, true);
    auto* lines = new QVBoxLayout(words);
    lines->setContentsMargins(10, 10, 10, 10);
    lines->setSpacing(6);
    wordsHead_ = label("remoteProfileHeading", words);
    wordsState_ = label("remoteProfileWords", words);
    lines->addWidget(wordsHead_);
    lines->addWidget(wordsState_);
    v->addWidget(words);

    v->addStretch(1);

    // Their contact link, once verified. Then the block, in the danger style.
    copy_ = new QPushButton(this);
    copy_->setObjectName(QStringLiteral("remoteProfileCopy"));
    copy_->setProperty("class", "secondary");
    copy_->setCursor(Qt::PointingHandCursor);
    copy_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    v->addWidget(copy_);
    cancel_ = new QPushButton(this);
    cancel_->setObjectName(QStringLiteral("remoteProfileCancel"));
    cancel_->setProperty("class", "secondary");
    cancel_->setCursor(Qt::PointingHandCursor);
    cancel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    v->addWidget(cancel_);
    connect(cancel_, &QPushButton::clicked, this, &RemoteProfilePanel::cancelRequestClicked);
    block_ = new QPushButton(this);
    block_->setObjectName(QStringLiteral("remoteProfileBlock"));
    block_->setProperty("class", "destructive");
    block_->setCursor(Qt::PointingHandCursor);
    block_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    v->addWidget(block_);
    connect(copy_, &QPushButton::clicked, this, &RemoteProfilePanel::copyLinkClicked);
    connect(block_, &QPushButton::clicked, this, [this] { emit blockClicked(!blocked_); });
}

void RemoteProfilePanel::setPerson(const QString& name, const QString& address, const QString& alias, const QString& home,
                                   bool verified, const QString& pictureHash) {
    pictureHash_ = pictureHash;
    name_ = name;
    address_ = address;
    alias_ = alias;
    home_ = home;
    verified_ = verified;
    refresh();
}

void RemoteProfilePanel::setAbout(const QString& bio, const QString& status, const QString& bannerHash) {
    bio_ = bio;
    status_ = status;
    bannerHash_ = bannerHash;
    refresh();
}

void RemoteProfilePanel::setActions(bool copyOffered, bool blocked, bool cancelOffered) {
    if (copyOffered_ == copyOffered && blocked_ == blocked && cancelOffered_ == cancelOffered) return;
    copyOffered_ = copyOffered;
    blocked_ = blocked;
    cancelOffered_ = cancelOffered;
    refresh();
}

void RemoteProfilePanel::showCopied() {
    copied_ = true;
    refresh();
    QTimer::singleShot(1500, this, [this] {
        copied_ = false;
        refresh();
    });
}

void RemoteProfilePanel::refresh() {
    banner_->picture->setPerson(synapsys::ui::personpicture::linked(name_, alias_, pictureHash_));
    nameLabel_->setText(name_);
    addressLabel_->setText(address_);
    linkedLabel_->setText(text("label.linkedVia").arg(home_));
    banner_->setStatus(status_);
    bioLabel_->setText(bio_);
    bioLabel_->setVisible(!bio_.isEmpty());
    // Their banner through the one strict decoder, as every picture from another server.
    const QString stored = bannerHash_.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(bannerHash_);
    banner_->setBanner(QPixmap::fromImage(AvatarCache::decodeUntrusted(QByteArray::fromBase64(stored.toLatin1()))),
                       synapsys::ui::avatar::colorFor(name_));

    wordsHead_->setText(text("label.safetyWords"));
    wordsState_->setText(verified_ ? text("label.compared") : text("label.notCompared"));
    synapsys::ui::setStyleProperty(wordsState_, "verified", verified_);

    // The foot's actions: names stay names (one call each).
    copy_->setVisible(copyOffered_);
    copy_->setText(copied_ ? text("button.copied") : text("button.copyContactLink"));
    cancel_->setVisible(cancelOffered_);
    cancel_->setText(text("button.cancelRequest"));
    block_->setText(blocked_ ? text("button.unblockAddress").arg(address_) : text("button.blockAddress").arg(address_));
    block_->setToolTip(synapsys::ui::plainToolTip(block_->text()));
}

QSize RemoteProfilePanel::sizeHint() const {
    return QSize(QFrame::sizeHint().width(), minimumSizeHint().height());
}

QStringList RemoteProfilePanel::texts() const {
    QStringList out{ nameLabel_->text(), addressLabel_->text(), linkedLabel_->text() };
    for (const QString& about : { status_, bio_ })
        if (!about.isEmpty()) out << about;
    out << wordsHead_->text() << wordsState_->text();
    if (copyOffered_) out << copy_->text();
    out << block_->text();
    return out;
}

void RemoteProfilePanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) refresh();
    QFrame::changeEvent(event);
}
