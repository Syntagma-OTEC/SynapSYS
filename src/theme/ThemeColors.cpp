#include "ThemeColors.h"

namespace synapsys::theme {

namespace {
    // The dark palette, for a role asked for before any theme is applied.
    const QHash<QString, QColor>& defaults() {
        static const QHash<QString, QColor> d = {
            { "bg-base", QColor(0x0f, 0x11, 0x15) },   { "bg-panel", QColor(0x16, 0x19, 0x1f) },
            { "bg-elevated", QColor(0x1c, 0x20, 0x27) }, { "bar", QColor(0x22, 0x26, 0x2e) },
            { "border", QColor(0x2a, 0x2e, 0x36) },    { "border-subtle", QColor(0x1f, 0x23, 0x2b) },
            { "border-hover", QColor(0x3a, 0x3f, 0x49) }, { "hover-surface", QColor(0x24, 0x28, 0x30) },
            { "accent", QColor(0x8c, 0x14, 0x18) },    { "accent-hover", QColor(0xb0, 0x1e, 0x23) },
            { "accent-pressed", QColor(0x6f, 0x0f, 0x14) }, { "text-primary", QColor(0xe0, 0xe0, 0xe4) },
            { "text-bright", QColor(0xf0, 0xf0, 0xf5) }, { "text-muted", QColor(0xa0, 0xa4, 0xac) },
            { "text-disabled", QColor(0x5a, 0x5e, 0x66) }, { "text-faint", QColor(0x72, 0x76, 0x7d) },
            { "link", QColor(0xd3, 0x2f, 0x2f) },      { "danger", QColor(0xf0, 0x62, 0x5d) },
            { "selected-text", QColor(0xff, 0xff, 0xff) },
        };
        return d;
    }
}

ThemeColors& ThemeColors::instance() {
    static ThemeColors colors;
    return colors;
}

QColor ThemeColors::color(const QString& role) const {
    const auto it = colors_.constFind(role);
    if (it != colors_.constEnd()) return *it;
    return defaults().value(role, QColor(Qt::magenta));
}

QColor ThemeColors::surface(const QString& role) const {
    QColor c = color(role);
    c.setAlphaF(c.alphaF() * surfaceOpacity_);
    return c;
}

void ThemeColors::setPalette(const QHash<QString, QString>& palette) {
    colors_.clear();
    for (auto it = palette.cbegin(); it != palette.cend(); ++it) {
        // Read the way the stylesheet reads it, so both agree on #AARRGGBB.
        const QColor c = QColor::fromString(it.value());
        if (c.isValid()) colors_.insert(it.key(), c);
    }

    emit changed();
}

void ThemeColors::setSurfaceOpacity(qreal opacity) {
    opacity = std::clamp(opacity, 0.0, 1.0);
    if (qFuzzyCompare(opacity, surfaceOpacity_)) return;
    surfaceOpacity_ = opacity;
    emit changed();
}

QColor mix(const QColor& a, const QColor& b, qreal t) {
    return QColor::fromRgbF(a.redF() * (1 - t) + b.redF() * t, a.greenF() * (1 - t) + b.greenF() * t, a.blueF() * (1 - t) + b.blueF() * t);
}

}
