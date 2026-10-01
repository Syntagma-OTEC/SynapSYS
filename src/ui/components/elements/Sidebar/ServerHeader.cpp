#include "ServerHeader.h"

#include "PanelButton.h"
#include "src/ui/PlainText.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/utils/AvatarCache.h"
#include "src/theme/WallpaperSurface.h"

#include <QEvent>
#include <QPainter>

namespace {
    constexpr int kHeight = 44;
    constexpr int kIcon   = 24;
    constexpr int kPad    = 10;
}

ServerHeader::ServerHeader(QWidget* parent) : QWidget(parent) {
    setObjectName("serverHeader");
    setAttribute(Qt::WA_StyledBackground, true);
    // Framed like the lists below it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    // The icon decodes off the paint thread; it shows once it lands.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { update(); });

    settings_ = new PanelButton(QStringLiteral(":/icons/assets/settings.svg"), QStringLiteral("text-bright"), this);
    settings_->setObjectName("serverHeaderSettings");
    settings_->hide();
    connect(settings_, &QToolButton::clicked, this, &ServerHeader::settingsRequested);
    disconnect_ = new PanelButton(QStringLiteral(":/icons/assets/disconnect.svg"), QStringLiteral("danger"), this);
    disconnect_->setObjectName("serverHeaderDisconnect");
    connect(disconnect_, &QToolButton::clicked, this, &ServerHeader::disconnectRequested);
    retranslate();
}

void ServerHeader::setServer(const QString& name, const QString& iconBase64) {
    name_ = name;
    icon_ = iconBase64;
    setToolTip(synapsys::ui::plainToolTip(name_));
    update();
}

void ServerHeader::setSettingsVisible(bool visible) {
    settings_->setVisible(visible);
    placeButtons();
    update();
}

void ServerHeader::placeButtons() {
    const int y = (height() - disconnect_->height()) / 2;
    disconnect_->move(width() - kPad + 4 - disconnect_->width(), y);
    settings_->move(disconnect_->x() - settings_->width(), y);
}

QSize ServerHeader::sizeHint() const {
    return QSize(200, kHeight);
}

void ServerHeader::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRect iconRect(kPad, (height() - kIcon) / 2, kIcon, kIcon);
    // The same round picture, or initial on a colour, as a member gets.
    p.drawPixmap(iconRect, MemberItemDelegate::avatarFor(name_, icon_, kIcon, QColor(), QColor()));

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    const int textX = iconRect.right() + 10;
    const int right = (settings_->isVisibleTo(this) ? settings_->x() : disconnect_->x()) - 6;
    const int textW = std::max(0, right - textX);
    p.setFont(nameFont);
    p.setPen(palette().text().color());
    p.drawText(QRect(textX, 0, textW, height()), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(name_, Qt::ElideRight, textW));
}

void ServerHeader::resizeEvent(QResizeEvent* event) {
    placeButtons();
    QWidget::resizeEvent(event);
}

void ServerHeader::changeEvent(QEvent* event) {
    if (event->type() == QEvent::LanguageChange) retranslate();
    QWidget::changeEvent(event);
}

void ServerHeader::retranslate() {
    settings_->setToolTip(tr("tooltip.serverSettings"));
    settings_->setAccessibleName(tr("tooltip.serverSettings"));
    disconnect_->setToolTip(tr("tooltip.disconnect"));
    disconnect_->setAccessibleName(tr("tooltip.disconnect"));
}
