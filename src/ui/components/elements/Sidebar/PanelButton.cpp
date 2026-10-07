#include "PanelButton.h"

#include "src/theme/ThemeColors.h"

#include <QIcon>
#include <QPainter>
#include <QSvgRenderer>

namespace {
    /** @brief The button, and the glyph in it. */
    constexpr int kButton = 28;
    constexpr int kGlyph  = 18;

    /**
     * @brief An SVG in one colour.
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
    icon.addPixmap(glyph(svg_, colors.color("text-muted"), devicePixelRatioF()), QIcon::Normal);
    icon.addPixmap(glyph(svg_, colors.color(hoverRole_), devicePixelRatioF()), QIcon::Active);
    setIcon(icon);
}
