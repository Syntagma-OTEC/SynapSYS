#include "SelfPanel.h"
#include "src/theme/Typography.h"
#include "src/theme/DisplayPrefs.h"

#include "src/model/User.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/ui/components/delegates/PresenceAvatar.h"
#include "src/media/AvatarCache.h"
#include "PanelButton.h"
#include "PresenceMenu.h"

#include <QContextMenuEvent>
#include <QEnterEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include "src/theme/WallpaperSurface.h"

namespace {
    constexpr int kHeight = 48;
    constexpr int kAvatar = 32;
    constexpr int kPad    = 10;
}

SelfPanel::SelfPanel(QWidget* parent) : QWidget(parent) {
    setObjectName("selfPanel");
    setAttribute(Qt::WA_StyledBackground, true);
    setAttribute(Qt::WA_Hover, true);

    // Framed like the lists above it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    // The picture decodes off the paint thread; it shows once it lands.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { update(); });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, this, qOverload<>(&QWidget::update));

    settings_ = new PanelButton(QStringLiteral(":/icons/assets/icons/gear.svg"), QStringLiteral("text-bright"), this);
    settings_->setObjectName("selfPanelSettings");
    connect(settings_, &QToolButton::clicked, this, &SelfPanel::settingsRequested);

    // While in a call: the microphone and the headphones, left of the gear (board Sidebar).
    mic_ = new PanelButton(QStringLiteral(":/icons/assets/icons/mic.svg"), QStringLiteral("text-bright"), this);
    mic_->setObjectName("selfPanelMic");
    mic_->hide();
    connect(mic_, &QToolButton::clicked, this, &SelfPanel::muteToggled);
    deafen_ = new PanelButton(QStringLiteral(":/icons/assets/icons/headphones.svg"), QStringLiteral("text-bright"), this);
    deafen_->setObjectName("selfPanelDeafen");
    deafen_->hide();
    connect(deafen_, &QToolButton::clicked, this, &SelfPanel::deafenToggled);

    retranslate();
}

void SelfPanel::retranslate() {
    settings_->setToolTip(tr("tooltip.selfPanelSettings"));
    settings_->setAccessibleName(tr("tooltip.selfPanelSettings"));
}

void SelfPanel::resizeEvent(QResizeEvent* event) {
    settings_->move(width() - kPad + 4 - settings_->width(), (height() - settings_->height()) / 2);
    deafen_->move(settings_->x() - deafen_->width(), settings_->y());
    mic_->move(deafen_->x() - mic_->width(), settings_->y());
    QWidget::resizeEvent(event);
}

void SelfPanel::setVoiceControls(bool inCall, bool muted, bool deafened) {
    inCall_ = inCall;
    mic_->setVisible(inCall);
    deafen_->setVisible(inCall);

    // Off in the danger colour, so one sees at a glance that nobody hears one.
    const bool micOff = muted || deafened;
    mic_->setGlyph(micOff ? QStringLiteral(":/icons/assets/icons/mic-off.svg") : QStringLiteral(":/icons/assets/icons/mic.svg"),
                   micOff ? QStringLiteral("danger") : QStringLiteral("text-muted"));
    deafen_->setGlyph(deafened ? QStringLiteral(":/icons/assets/icons/headphones-off.svg")
                               : QStringLiteral(":/icons/assets/icons/headphones.svg"),
                      deafened ? QStringLiteral("danger") : QStringLiteral("text-muted"));
    mic_->setToolTip(micOff ? tr("tooltip.voiceUnmute") : tr("tooltip.voiceMute"));
    deafen_->setToolTip(deafened ? tr("tooltip.voiceUndeafen") : tr("tooltip.voiceDeafen"));
    mic_->setAccessibleName(mic_->toolTip());
    deafen_->setAccessibleName(deafen_->toolTip());
    update();
}

void SelfPanel::setUser(const synapsys::model::User& user) {
    name_ = user.username();
    shown_ = user.shownName();
    avatar_ = user.profilePicture();
    status_ = user.customStatus();

    // Escaped: a tooltip would otherwise read a status as markup.
    setToolTip(status_.isEmpty() ? QString()
                                 : QStringLiteral("<p style=\"white-space:pre-wrap\">%1</p>").arg(status_.toHtmlEscaped()));
    update();
}

void SelfPanel::setPresence(synapsys::model::Presence presence) {
    if (presence_ == presence) return;
    presence_ = presence;
    update();
}

void SelfPanel::contextMenuEvent(QContextMenuEvent* event) {
    emit presenceMenuRequested(event->globalPos());
    event->accept();
}

QSize SelfPanel::sizeHint() const {
    return QSize(200, kHeight);
}

void SelfPanel::paintEvent(QPaintEvent* event) {
    // With reduce motion on, your picture moves while the pointer is over the panel.
    const synapsys::theme::DisplayPrefs::Play play(hovered_);
    QWidget::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor text = palette().text().color();
    if (hovered_) {
        // Inside the panel's own border, the same wash a hovered list row gets.
        QColor wash = text;
        wash.setAlpha(16);
        QPainterPath path;
        path.addRoundedRect(QRectF(rect()).adjusted(3, 3, -3, -3), 6, 6);
        p.fillPath(path, wash);
    }

    const QRect avatarRect(kPad, (height() - kAvatar) / 2, kAvatar, kAvatar);
    PresenceAvatar::paint(&p, avatarRect, MemberItemDelegate::avatarFor(name_, avatar_, kAvatar, QColor(), QColor()),
                          PresenceMenu::markFor(presence_), devicePixelRatioF());

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics nfm(nameFont);

    QFont statusFont = font();
    statusFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, statusFont);
    const QFontMetrics sfm(statusFont);

    // With no status of their own, the line says what they show.
    const QString second = status_.isEmpty() ? PresenceMenu::label(presence_) : status_;
    const int textX = avatarRect.right() + 10;
    // Up to the button, not under it.
    const int textW = std::max(0, (inCall_ ? mic_->x() : settings_->x()) - 6 - textX);
    const int top = (height() - nfm.height() - sfm.height()) / 2;

    p.setFont(nameFont);
    p.setPen(text);
    p.drawText(QRect(textX, top, textW, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               nfm.elidedText(shown_, Qt::ElideRight, textW));

    QColor muted = text;
    muted.setAlphaF(0.62);
    p.setFont(statusFont);
    p.setPen(muted);
    p.drawText(QRect(textX, top + nfm.height(), textW, sfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               sfm.elidedText(second, Qt::ElideRight, textW));
}

void SelfPanel::mousePressEvent(QMouseEvent* event) {
    pressed_ = event->button() == Qt::LeftButton;
    QWidget::mousePressEvent(event);
}

void SelfPanel::mouseReleaseEvent(QMouseEvent* event) {
    const bool click = pressed_ && event->button() == Qt::LeftButton && rect().contains(event->position().toPoint());
    pressed_ = false;
    if (click) emit clicked(QRect(mapToGlobal(QPoint(0, 0)), size()));
    QWidget::mouseReleaseEvent(event);
}

void SelfPanel::enterEvent(QEnterEvent* event) {
    hovered_ = true;
    update();
    QWidget::enterEvent(event);
}

void SelfPanel::leaveEvent(QEvent* event) {
    hovered_ = false;
    update();
    QWidget::leaveEvent(event);
}

void SelfPanel::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) {
        retranslate();
        update();
    }

    QWidget::changeEvent(event);
}
