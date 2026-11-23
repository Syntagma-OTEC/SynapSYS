#include "ServerHeader.h"
#include "src/theme/Typography.h"

#include "src/ui/base/widgets/PanelButton.h"
#include "src/ui/base/PlainText.h"
#include "src/ui/people/MemberItemDelegate.h"
#include "src/media/AvatarCache.h"
#include "src/theme/WallpaperSurface.h"

#include <QEvent>
#include <QPainter>

namespace {
    constexpr int kHeight     = 44;
    constexpr int kTallHeight = 58; ///< With the message under the name.
    constexpr int kIcon       = 24;
    constexpr int kTallIcon   = 32;
    constexpr int kPad        = 10;
}

int ServerHeader::lineHeight() {
    return kHeight;
}

ServerHeader::ServerHeader(QWidget* parent) : QWidget(parent) {
    setObjectName("serverHeader");
    setAttribute(Qt::WA_StyledBackground, true);

    // Framed like the lists below it, so a wallpaper shows through it the same way.
    setProperty(synapsys::theme::WallpaperSurface::kPanelProperty, true);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    // The icon decodes off the paint thread; it shows once it lands.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, [this](const QString&) { update(); });
    // An animated picture moves while the header shows it.
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, this, [this] {
        if (animated_ && isVisible()) update();
    });

    settings_ = new PanelButton(QStringLiteral(":/icons/assets/icons/gear.svg"), QStringLiteral("text-bright"), this);
    settings_->setObjectName("serverHeaderSettings");
    settings_->hide();
    connect(settings_, &QToolButton::clicked, this, &ServerHeader::settingsRequested);

    disconnect_ = new PanelButton(QStringLiteral(":/icons/assets/icons/logout.svg"), QStringLiteral("danger"), this);
    disconnect_->setObjectName("serverHeaderDisconnect");
    connect(disconnect_, &QToolButton::clicked, this, &ServerHeader::disconnectRequested);

    // In Disconnect's place while the switcher is on the header: the saved servers, Disconnect the last of them.
    servers_ = new PanelButton(QStringLiteral(":/icons/assets/icons/chevrons-up-down.svg"), QStringLiteral("text-bright"), this);
    servers_->setObjectName("serverHeaderServers");
    connect(servers_, &QToolButton::clicked, this, [this] {
        emit serversRequested(mapToGlobal(QPoint(0, height() + 4)));
    });
    setSwitcherShown(true);

    retranslate();
}

void ServerHeader::setServer(const QString& name, const QString& iconBase64) {
    name_ = name;
    icon_ = iconBase64;
    // "R0lGOD" is how "GIF8", every GIF's start, reads in base64.
    animated_ = icon_.startsWith(QLatin1String("R0lGOD"));
    setToolTip(synapsys::ui::plainToolTip(message_.isEmpty() ? name_ : name_ + QLatin1Char('\n') + message_));
    update();
}

void ServerHeader::setMessage(const QString& message) {
    const QString shown = message.simplified();
    if (shown == message_) return;

    const bool tallBefore = !message_.isEmpty();
    message_ = shown;

    // The whole of it where one line cannot hold it.
    setToolTip(synapsys::ui::plainToolTip(message_.isEmpty() ? name_ : name_ + QLatin1Char('\n') + message_));
    if (tallBefore != !message_.isEmpty()) {
        updateGeometry();
        emit heightChanged();
    }
    update();
}

void ServerHeader::setSettingsVisible(bool visible) {
    settings_->setVisible(visible);
    placeButtons();
    update();
}

void ServerHeader::setSwitcherShown(bool shown) {
    servers_->setVisible(shown && !preview_);
    disconnect_->setVisible(!shown && !preview_);
    placeButtons();
    update();
}

void ServerHeader::setPreview() {
    preview_ = true;
    settings_->hide();
    disconnect_->hide();
    servers_->hide();
    update();
}

void ServerHeader::placeButtons() {
    // The two share the far end: one of them shows.
    const int y = (height() - disconnect_->height()) / 2;
    disconnect_->move(width() - kPad + 4 - disconnect_->width(), y);
    servers_->move(disconnect_->pos());
    settings_->move(disconnect_->x() - settings_->width(), y);
}

QSize ServerHeader::sizeHint() const {
    return QSize(200, message_.isEmpty() ? kHeight : kTallHeight);
}

void ServerHeader::paintEvent(QPaintEvent* event) {
    QWidget::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool tall = !message_.isEmpty();
    const int icon = tall ? kTallIcon : kIcon;
    const QRect iconRect(kPad, (height() - icon) / 2, icon, icon);

    // The same round picture, or initial on a colour, as a member gets.
    p.drawPixmap(iconRect, MemberItemDelegate::avatarFor(name_, icon_, icon, QColor(), QColor(), MemberItemDelegate::serverKey(icon_)));

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics fm(nameFont);
    const int textX = iconRect.right() + 10;
    const int right = (settings_->isVisibleTo(this) ? settings_->x()
                       : disconnect_->isVisibleTo(this) || servers_->isVisibleTo(this) ? disconnect_->x() : width() - kPad + 6) - 6;
    const int textW = std::max(0, right - textX);
    p.setFont(nameFont);
    p.setPen(palette().text().color());

    if (!tall) {
        p.drawText(QRect(textX, 0, textW, height()), Qt::AlignLeft | Qt::AlignVCenter,
                   fm.elidedText(name_, Qt::ElideRight, textW));
        return;
    }

    // The name over the message, the pair centred together.
    QFont messageFont = font();
    messageFont = synapsys::theme::textFont(synapsys::theme::Text::Meta, messageFont);
    const QFontMetrics mfm(messageFont);
    const int gap = 1;
    const int top = (height() - fm.height() - gap - mfm.height()) / 2;
    p.drawText(QRect(textX, top, textW, fm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               fm.elidedText(name_, Qt::ElideRight, textW));

    QColor muted = palette().text().color();
    muted.setAlpha(165);
    p.setFont(messageFont);
    p.setPen(muted);
    p.drawText(QRect(textX, top + fm.height() + gap, textW, mfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               mfm.elidedText(message_, Qt::ElideRight, textW));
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
    servers_->setToolTip(tr("tooltip.switchServer"));
    servers_->setAccessibleName(tr("tooltip.switchServer"));
}
