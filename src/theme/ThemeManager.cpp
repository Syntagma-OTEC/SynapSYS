#include "ThemeManager.h"
#include "ThemeColors.h"
#include "src/utils/AppPaths.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QDebug>

#include <algorithm>

using synapsys::utils::appDataDir;
using synapsys::theme::ThemeManager;
using synapsys::theme::ThemeInfo;
using synapsys::theme::ThemeKind;

namespace {
    const QRegularExpression kHexColorRE(R"(^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$)");

    constexpr auto kFallBackPaletteResource = ":/style/assets/themes/fallback-palette.ini";
    constexpr auto kLightPaletteResource    = ":/style/assets/themes/light-palette.ini";
    constexpr auto kTemplateResource        = ":/style/assets/themes/template.qss";
}

ThemeManager::ThemeManager(QObject* parent) : QObject(parent) {}

ThemeManager::~ThemeManager() = default;

void ThemeManager::initialize() {
    loadFallbackPalette();
    registerBuiltInThemes();
    scanUserThemes();

    QSettings settings;
    const QString wanted = settings.value(kSettingsKey, "dark").toString();

    if (!applyTheme(wanted)) {
        qWarning() << "Saved theme " << wanted << " is unavailable -> falling back to default.";
        applyTheme("dark");
    }
}

QString ThemeManager::userThemesDirPath() {
    return appDataDir() + "/themes";
}

void ThemeManager::registerBuiltInThemes() {
    themes_.append(ThemeInfo{"dark", "Dark", ThemeKind::BuiltIn, QString()});
    themes_.append(ThemeInfo{"light", "Light", ThemeKind::BuiltIn, QString()});
}

void ThemeManager::scanUserThemes() {
    QDir dir(userThemesDirPath());
    if (!dir.exists()) {
        dir.mkpath(".");
        return;
    }

    const QStringList files = dir.entryList(QStringList() << "*.ini", QDir::Files, QDir::Name);

    for (const QString& fileName : files) {
        const QString id = QFileInfo(fileName).completeBaseName();

        if (id.isEmpty() || id == "dark" || id == "light") {
            qWarning() << "+Skipping user theme with reserved/invalid id: " << fileName;
            continue;
        }

        const bool duplicate = std::any_of(themes_.cbegin(), themes_.cend(), [&](const ThemeInfo& t) {return t.id == id; });

        if (duplicate) {
            qWarning() << "Skipping user theme with duplicate id: " << fileName;
            continue;
        }

        const QString fullPath = dir.filePath(fileName);
        QString displayName;
        loadPalette(fullPath, &displayName);
        if (displayName.isEmpty()) displayName = id;

        themes_.append(ThemeInfo{id, displayName, ThemeKind::UserDefined, fullPath});
    }
}

void ThemeManager::loadFallbackPalette() {
    QSettings ini(kFallBackPaletteResource, QSettings::IniFormat);
    ini.beginGroup("Colors");
    for (const QString& key : ini.childKeys()) {
        const QString value = ini.value(key).toString();
        if (isValidHexColor(value)) {
            fallbackPalette_.insert(key, value);
        } else {
            // Should not happen for bundled resource. Indicates packaging bug.
            qWarning() << "Invalid hex in bundled fallback palette for role " << key;
        }
    }
    ini.endGroup();
}

bool ThemeManager::isValidHexColor(const QString& value) {
    return kHexColorRE.match(value).hasMatch();
}

QHash<QString,QString> ThemeManager::loadPalette(const QString& iniPath, QString* outDisplayName) const {
    // Every role starts pre-filled from the fallback so a theme with gaps (or corrupted/partial file) always resolves to something coherent.
    QHash<QString, QString> palette = fallbackPalette_;

    QSettings ini(iniPath, QSettings::IniFormat);

    if (outDisplayName) {
        ini.beginGroup("Theme");
        *outDisplayName = ini.value("Name").toString();
        ini.endGroup();
    }

    ini.beginGroup("Colors");
    for (const QString& key : ini.childKeys()) {
        if (!fallbackPalette_.contains(key)) continue;

        const QString value = ini.value(key).toString();
        if (isValidHexColor(value)) {
            palette.insert(key, value);
        } else {
            qWarning() << "Ignoring invalid color for role" << key << "in" << iniPath
                      << "(expected #RRGGBB or #RRGGBBAA, got:" << value << ") — using fallback";
        }
    }
    ini.endGroup();

    return palette;
}

QString ThemeManager::renderTemplate(const QHash<QString, QString>& palette) const {
    QFile file(kTemplateResource);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "Failed to open theme template resource.";
        return QString();
    }

    QString qss = QString::fromUtf8(file.readAll());
    // The marks first: their tokens hold a role's name, which the palette would replace.
    const QString onAccent = palette.value(QStringLiteral("selected-text"), QStringLiteral("#ffffff"));
    const QString disabled = palette.value(QStringLiteral("text-disabled"), QStringLiteral("#808080"));
    qss.replace(QStringLiteral("@check-mark@"), markPath(QStringLiteral("check"), onAccent));
    qss.replace(QStringLiteral("@check-mark-disabled@"), markPath(QStringLiteral("check"), disabled));
    qss.replace(QStringLiteral("@radio-mark@"), markPath(QStringLiteral("radio"), onAccent));
    qss.replace(QStringLiteral("@radio-mark-disabled@"), markPath(QStringLiteral("radio"), disabled));
    for (auto it = palette.cbegin(); it != palette.cend(); ++it) {
        qss.replace("@" + it.key() + "@", it.value());
    }
    return qss;
}

QString ThemeManager::markPath(const QString& kind, const QString& colour) const {
    if (!isValidHexColor(colour)) return QString();
    if (!marks_) marks_ = std::make_unique<QTemporaryDir>();
    if (!marks_->isValid()) return QString();

    // Named by the colour: Qt keeps a picture by its path, so a mark in a new
    // colour has to be a new file.
    const QString path = marks_->filePath(kind + QLatin1Char('-') + colour.mid(1).toLower() + QStringLiteral(".svg"));
    if (QFileInfo::exists(path)) return path;

    // SVG takes the colour and its opacity apart: #RRGGBB, then the AA if there is one.
    const QString rgb = colour.left(7);
    const QString opacity = colour.size() == 9
        ? QString::number(colour.mid(7, 2).toInt(nullptr, 16) / 255.0, 'f', 3) : QStringLiteral("1");

    // A 16 by 16 indicator: a tick, or a dot in the middle.
    const QString body = kind == QLatin1String("check")
        ? QStringLiteral("<path d=\"M3.8 8.4 L6.7 11.2 L12.2 5\" fill=\"none\" stroke=\"%1\" stroke-opacity=\"%2\" "
                         "stroke-width=\"2\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>")
        : QStringLiteral("<circle cx=\"8\" cy=\"8\" r=\"3.5\" fill=\"%1\" fill-opacity=\"%2\"/>");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) return QString();
    file.write(QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\" viewBox=\"0 0 16 16\">%1</svg>\n")
                   .arg(body.arg(rgb, opacity)).toUtf8());
    return path;
}

bool ThemeManager::applyBuiltIn(const ThemeInfo& info) {
    // Built from the same template as a user theme, only from a palette
    // shipped in the resources: one stylesheet for every theme.
    const QHash<QString, QString> palette = info.id == "light" ? loadPalette(kLightPaletteResource, nullptr) : fallbackPalette_;
    const QString qss = renderTemplate(palette);
    if (qss.isEmpty()) return false;

    qApp->setStyleSheet(qss);
    ThemeColors::instance().setPalette(palette);
    return true;
}

bool ThemeManager::applyUserDefined(const ThemeInfo& info) {
    QString unusedDisplayname;
    const QHash<QString, QString> palette = loadPalette(info.sourcePath, &unusedDisplayname);

    const QString qss = renderTemplate(palette);
    if (qss.isEmpty()) return false;

    qApp->setStyleSheet(qss);
    ThemeColors::instance().setPalette(palette);
    return true;
}

bool ThemeManager::applyTheme(const QString& id) {
    const auto it = std::find_if(themes_.cbegin(), themes_.cend(),
        [&](const ThemeInfo& t){ return t.id == id; });

    if (it == themes_.cend()) return false;

    const bool ok = (it->kind == ThemeKind::BuiltIn) ? applyBuiltIn(*it) : applyUserDefined(*it);
    if (!ok) return false;

    currentThemeId_ = id;
    QSettings settings;
    settings.setValue(kSettingsKey, id);

    emit themeChanged(id);
    return true;
}
