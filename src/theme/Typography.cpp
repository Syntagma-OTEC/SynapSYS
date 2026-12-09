#include "Typography.h"

#include "DisplayPrefs.h"
#include "ThemeColors.h"

#include <QFontDatabase>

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

QFont monospaceFont(Text text, QFont::Weight weight) {
    QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setFamilies({ QStringLiteral("IBM Plex Mono"), f.family() });
    f.setPixelSize(textSize(text));
    f.setWeight(weight);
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
