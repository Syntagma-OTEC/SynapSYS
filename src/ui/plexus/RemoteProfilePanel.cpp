/**
 * @file RemoteProfilePanel.cpp
 * @brief Implementation of RemoteProfilePanel.h.
 * @author SashexSRB
 */

#include "RemoteProfilePanel.h"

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

    /** @return A card of the board's: 10 px in, 6 px between its lines. */
    QFrame* card(QWidget* parent, QVBoxLayout*& lines) {
        auto* c = new QFrame(parent);
        c->setObjectName(QStringLiteral("remoteProfileCard"));
        c->setAttribute(Qt::WA_StyledBackground, true);
        lines = new QVBoxLayout(c);
        lines->setContentsMargins(10, 10, 10, 10);
        lines->setSpacing(6);
        return c;
    }
}

/** @brief Their banner across the panel's top, its corners rounded; hidden while there is none. */
class RemoteProfilePanel::BannerStrip : public QWidget {
public:
    using QWidget::QWidget;

    void setPicture(const QPixmap& picture) {
        picture_ = picture;
        setVisible(!picture.isNull());
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath round;
        round.addRoundedRect(QRectF(rect()), 8, 8);
        p.setClipPath(round);
        synapsys::ui::avatar::paintCovered(&p, rect(), picture_);
    }

private:
    QPixmap picture_;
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

    // The board's panel: 16 px over and under, 14 px at the sides, 12 px between its parts.
    auto* v = new QVBoxLayout(content);
    v->setContentsMargins(14, 16, 14, 16);
    v->setSpacing(12);

    banner_ = new BannerStrip(this);
    banner_->setObjectName(QStringLiteral("remoteProfileBanner"));
    banner_->setFixedHeight(72);
    banner_->hide();
    v->addWidget(banner_);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this] { if (!bannerHash_.isEmpty() && banner_->isHidden()) refresh(); });
    picture_ = new synapsys::ui::PersonPicture(64, 22, QStringLiteral("bg-panel"), this);
    v->addWidget(picture_, 0, Qt::AlignLeft);

    auto* who = new QVBoxLayout;
    who->setSpacing(2);
    nameLabel_ = label("remoteProfileName", this);
    addressLabel_ = label("remoteProfileAddress", this);
    statusLabel_ = label("remoteProfileStatus", this);
    who->addWidget(nameLabel_);
    who->addWidget(addressLabel_);
    who->addWidget(statusLabel_);
    v->addLayout(who);
    bioLabel_ = label("remoteProfileBio", this);
    v->addWidget(bioLabel_);

    // SERVER: who carries them, and what is not taken from there.
    QVBoxLayout* lines = nullptr;
    QFrame* server = card(this, lines);
    serverHead_ = label("remoteProfileHeading", server);
    serverLine_ = label("remoteProfileLine", server);
    serverNote_ = label("remoteProfileNote", server);
    lines->addWidget(serverHead_);
    lines->addWidget(serverLine_);
    lines->addWidget(serverNote_);
    v->addWidget(server);

    // SAFETY WORDS: compared or not.
    QFrame* words = card(this, lines);
    wordsHead_ = label("remoteProfileHeading", words);
    wordsState_ = label("remoteProfileWords", words);
    lines->addWidget(wordsHead_);
    lines->addWidget(wordsState_);
    v->addWidget(words);

    v->addStretch(1);

    // Their contact link, once verified; else what it takes. Then the block, in the danger style.
    copyNote_ = label("remoteProfileNote", this);
    v->addWidget(copyNote_);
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

    // What their server sees of the two of them.
    foot_ = label("remoteProfileNote", this);
    v->addWidget(foot_);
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

void RemoteProfilePanel::setCallsRelayed(bool relayed) {
    if (callsRelayed_ == relayed) return;
    callsRelayed_ = relayed;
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
    picture_->setPerson(synapsys::ui::personpicture::linked(name_, alias_, pictureHash_));
    nameLabel_->setText(name_);
    addressLabel_->setText(address_);
    statusLabel_->setText(status_);
    statusLabel_->setVisible(!status_.isEmpty());
    bioLabel_->setText(bio_);
    bioLabel_->setVisible(!bio_.isEmpty());
    // Their banner through the one strict decoder, as every picture from another server.
    const QString stored = bannerHash_.isEmpty() ? QString() : synapsys::utils::AvatarStore::instance().get(bannerHash_);
    banner_->setPicture(QPixmap::fromImage(AvatarCache::decodeUntrusted(QByteArray::fromBase64(stored.toLatin1()))));

    // One call each: a name holding "%2" stays a name.
    serverHead_->setText(text("label.server"));
    serverLine_->setText(text("label.linkedBy").arg(alias_, home_));
    serverNote_->setText(callsRelayed_ ? text("label.serverNoteCalls").arg(alias_, home_) : text("label.serverNote").arg(alias_));
    wordsHead_->setText(text("label.safetyWords"));
    wordsState_->setText(verified_ ? text("label.compared") : text("label.notCompared"));
    synapsys::ui::setStyleProperty(wordsState_, "verified", verified_);
    foot_->setText(text("label.serverSees").arg(alias_));

    // The foot's actions: names stay names (one call each).
    copy_->setVisible(copyOffered_);
    copyNote_->setVisible(!copyOffered_);
    copy_->setText(copied_ ? text("button.copied") : text("button.copyContactLink"));
    copyNote_->setText(text("label.copyLinkNote").arg(name_));
    cancel_->setVisible(cancelOffered_);
    cancel_->setText(text("button.cancelRequest"));
    block_->setText(blocked_ ? text("button.unblockAddress").arg(address_) : text("button.blockAddress").arg(address_));
    block_->setToolTip(synapsys::ui::plainToolTip(block_->text()));
}

QSize RemoteProfilePanel::sizeHint() const {
    return QSize(QFrame::sizeHint().width(), minimumSizeHint().height());
}

QStringList RemoteProfilePanel::texts() const {
    QStringList out{ nameLabel_->text(), addressLabel_->text() };
    for (QLabel* about : { statusLabel_, bioLabel_ })
        if (!about->isHidden()) out << about->text();
    out << serverHead_->text() << serverLine_->text() << serverNote_->text() << wordsHead_->text() << wordsState_->text();
    out << (copyOffered_ ? copy_->text() : copyNote_->text()) << block_->text() << foot_->text();
    return out;
}

void RemoteProfilePanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) refresh();
    QFrame::changeEvent(event);
}
