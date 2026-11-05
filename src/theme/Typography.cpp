#include "Typography.h"

#include "DisplayPrefs.h"
#include "ThemeColors.h"

namespace synapsys::theme {

namespace {
    struct Named {
        Text text;
        const char* key;
    };

    // In order, from the largest; the stylesheet names them by these keys.
    constexpr Named kNames[] = {
        { Text::Display, "display" }, { Text::Title, "title" }, { Text::Heading, "heading" }, { Text::Body, "body" },
        { Text::Meta, "meta" }, { Text::Label, "label" }, { Text::FinePrint, "fine" }, { Text::Badge, "badge" },
    };
}

TextStyle textStyle(Text text) {
    switch (text) {
        case Text::Display:   return { 24, QFont::DemiBold, "text-bright", false };
        case Text::Title:     return { 20, QFont::DemiBold, "text-bright", false };
        case Text::Heading:   return { 16, QFont::DemiBold, "text-bright", false };
        case Text::Body:      return { 16, QFont::Normal, "text-primary", false };
        case Text::Meta:      return { 14, QFont::Normal, "text-muted", false };
        case Text::Label:     return { 13, QFont::DemiBold, "text-muted", false };
        case Text::FinePrint: return { 12, QFont::Normal, "text-faint", true };
        case Text::Badge:     return { 11, QFont::Bold, "text-muted", false };
    }
    return {};
}

int textSize(Text text) {
    return DisplayPrefs::textPx(textStyle(text).px);
}

QFont textFont(Text text, const QFont& base) {
    QFont f = base;
    const TextStyle s = textStyle(text);
    if (text != Text::Body) f.setPixelSize(DisplayPrefs::textPx(s.px));
    f.setBold(false);
    f.setWeight(s.weight);
    return f;
}

QColor textColor(Text text) {
    return ThemeColors::instance().color(QLatin1String(textStyle(text).color));
}

void addTypographyTokens(QHash<QString, QString>& tokens) {
    for (const Named& n : kNames) {
        const TextStyle s = textStyle(n.text);
        const QString key = QStringLiteral("type-") + QLatin1String(n.key);
        tokens.insert(key + QStringLiteral("-size"), QString::number(s.px) + QStringLiteral("px"));
        tokens.insert(key + QStringLiteral("-weight"), QString::number(s.weight == QFont::Normal ? 400 : s.weight == QFont::DemiBold ? 600 : 700));
    }
}

}
