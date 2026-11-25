#include "PanelButton.h"
#include "src/theme/Typography.h"

#include "src/theme/ThemeColors.h"
#include "src/ui/base/Icons.h"

#include <QIcon>
#include <QPainter>

#include <algorithm>

namespace {
    /** @brief The button, and the glyph in it. */
    constexpr int kButton = 28;
    constexpr int kGlyph  = 18;
}

PanelButton::PanelButton(const QString& svg, const QString& hoverRole, QWidget* parent)
    : QToolButton(parent), svg_(svg), hoverRole_(hoverRole) {
    setAutoRaise(true);
    setFixedSize(kButton, kButton);
    setIconSize(QSize(kGlyph, kGlyph));
    setCursor(Qt::PointingHandCursor);

    connect(&synapsys::theme::ThemeColors::instance(), &synapsys::theme::ThemeColors::changed,
            this, &PanelButton::refreshIcon);
    refreshIcon();
}

void PanelButton::refreshIcon() {
    const auto& colors = synapsys::theme::ThemeColors::instance();
    QIcon icon;
    // Active is what a raised tool button shows while pointed at.
    icon.addPixmap(synapsys::ui::tintedIcon(svg_, kGlyph, colors.color(restRole_), devicePixelRatioF()), QIcon::Normal);
    icon.addPixmap(synapsys::ui::tintedIcon(svg_, kGlyph, colors.color(hoverRole_), devicePixelRatioF()), QIcon::Active);
    setIcon(icon);
}

void PanelButton::setGlyph(const QString& svg, const QString& restRole) {
    if (svg == svg_ && restRole == restRole_) return;
    svg_ = svg;
    restRole_ = restRole;
    refreshIcon();
}

void PanelButton::setBadge(int count) {
    count = std::max(0, count);
    if (count == badge_) return;
    badge_ = count;
    update();
}

void PanelButton::paintEvent(QPaintEvent* event) {
    QToolButton::paintEvent(event);
    if (badge_ <= 0) return;

    // Over the glyph's top right, however wide the button, inside it: nothing outside it is painted.
    QFont font = this->font();
    font = synapsys::theme::textFont(synapsys::theme::Text::Badge, font);
    font.setBold(true);
    const QString text = badge_ > 99 ? QStringLiteral("99+") : QString::number(badge_);
    const int h = 13;
    const int w = std::max(h, QFontMetrics(font).horizontalAdvance(text) + 6);
    const QRectF pill(std::min(width(), (width() + height()) / 2) - w, 0, w, h);

    const QColor fill = synapsys::theme::ThemeColors::instance().color(QStringLiteral("danger"));
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill.isValid() ? fill : QColor(210, 60, 65));
    painter.drawRoundedRect(pill, h / 2.0, h / 2.0);
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(pill, Qt::AlignCenter, text);
}
