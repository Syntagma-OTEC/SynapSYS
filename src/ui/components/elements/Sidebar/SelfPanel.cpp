#include "SelfPanel.h"

#include "src/model/User.h"
#include "src/ui/components/delegates/MemberItemDelegate.h"
#include "src/ui/components/delegates/PresenceAvatar.h"
#include "src/utils/AvatarCache.h"
#include "src/theme/ThemeColors.h"

#include <QEnterEvent>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <QToolButton>

#include "src/theme/WallpaperSurface.h"

namespace {
    constexpr int kHeight = 48;
    constexpr int kAvatar = 32;
    constexpr int kPad    = 10;

    /** @brief The disconnect button, and the glyph in it. */
    constexpr int kButton = 28;
    constexpr int kGlyph  = 18;

    /**
     * @brief An SVG in one colour, as the icons ship in a neutral grey.
     * @param resource The SVG.
     * @param colour What to paint it in.
     * @param ratio The screen's device pixel ratio.
     * @return The glyph.
     */
    QPixmap glyph(const QString& resource, const QColor& colour, qreal ratio) {
        QPixmap pm(QSize(kGlyph, kGlyph) * ratio);
        pm.fill(Qt::transparent);
        {
            QPainter painter(&pm);
            QSvgRenderer renderer(resource);
            renderer.render(&painter, QRectF(0, 0, pm.width(), pm.height()));
            painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
            painter.fillRect(pm.rect(), colour);
        }
        pm.setDevicePixelRatio(ratio);
        return pm;
    }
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

    disconnect_ = new QToolButton(this);
    disconnect_->setObjectName("selfPanelDisconnect");
    disconnect_->setAutoRaise(true);
    disconnect_->setFixedSize(kButton, kButton);
    disconnect_->setIconSize(QSize(kGlyph, kGlyph));
    disconnect_->setCursor(Qt::PointingHandCursor);
    connect(disconnect_, &QToolButton::clicked, this, &SelfPanel::disconnectRequested);
    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            this, &SelfPanel::refreshDisconnectIcon);
    refreshDisconnectIcon();
    retranslate();
}

void SelfPanel::refreshDisconnectIcon() {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    const QString svg = QStringLiteral(":/icons/assets/disconnect.svg");
    QIcon icon;
    // Active is what a raised tool button shows while pointed at.
    icon.addPixmap(glyph(svg, colors.color("text-muted"), devicePixelRatioF()), QIcon::Normal);
    icon.addPixmap(glyph(svg, colors.color("danger"), devicePixelRatioF()), QIcon::Active);
    disconnect_->setIcon(icon);
}

void SelfPanel::retranslate() {
    disconnect_->setToolTip(tr("tooltip.selfPanelDisconnect"));
    disconnect_->setAccessibleName(tr("tooltip.selfPanelDisconnect"));
}

void SelfPanel::resizeEvent(QResizeEvent* event) {
    disconnect_->move(width() - kPad + 4 - kButton, (height() - kButton) / 2);
    QWidget::resizeEvent(event);
}

void SelfPanel::setUser(const synapsys::model::User& user) {
    name_ = user.username();
    avatar_ = user.profilePicture();
    status_ = user.customStatus();
    // Escaped: a tooltip would otherwise read a status as markup.
    setToolTip(status_.isEmpty() ? QString()
                                 : QStringLiteral("<p style=\"white-space:pre-wrap\">%1</p>").arg(status_.toHtmlEscaped()));
    update();
}

QSize SelfPanel::sizeHint() const {
    return QSize(200, kHeight);
}

void SelfPanel::paintEvent(QPaintEvent* event) {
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
                          PresenceAvatar::online(), devicePixelRatioF());

    QFont nameFont = font();
    nameFont.setWeight(QFont::DemiBold);
    const QFontMetrics nfm(nameFont);
    QFont statusFont = font();
    statusFont.setPointSizeF(std::max(7.0, font().pointSizeF() * 0.85));
    const QFontMetrics sfm(statusFont);

    // Someone logged in is connected; with no status of their own, that is what the line says.
    const QString second = status_.isEmpty() ? tr("label.presenceOnline") : status_;
    const int textX = avatarRect.right() + 10;
    // Up to the button, not under it.
    const int textW = std::max(0, disconnect_->x() - 6 - textX);
    const int top = (height() - nfm.height() - sfm.height()) / 2;

    p.setFont(nameFont);
    p.setPen(text);
    p.drawText(QRect(textX, top, textW, nfm.height()), Qt::AlignLeft | Qt::AlignVCenter,
               nfm.elidedText(name_, Qt::ElideRight, textW));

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
