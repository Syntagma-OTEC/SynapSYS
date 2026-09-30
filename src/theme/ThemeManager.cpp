#include "ThemeManager.h"
#include "ThemeColors.h"
#include "src/utils/AppPaths.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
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
    constexpr auto kDarkThemeResource       = ":/style/assets/themes/SynapSYS-Dark.qss";
    constexpr auto kLightThemeResource      = ":/style/assets/themes/SynapSYS-Light.qss";
}

ThemeManager::ThemeManager(QObject* parent) : QObject(parent) {}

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
    for (auto it = palette.cbegin(); it != palette.cend(); ++it) {
        qss.replace("@" + it.key() + "@", it.value());
    }
    return qss;
}

bool ThemeManager::applyBuiltIn(const ThemeInfo& info) {
    const QString resource = (info.id == "light") ? kLightThemeResource : kDarkThemeResource;

    QFile file(resource);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        qWarning() << "Failed to open built-in theme resource: " << resource;
        return false;
    };

    qApp->setStyleSheet(QString::fromUtf8(file.readAll()));
    // The hand-written stylesheets are made from these palettes; hand-painted
    // surfaces read them to match.
    ThemeColors::instance().setPalette(info.id == "light" ? loadPalette(kLightPaletteResource, nullptr) : fallbackPalette_);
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
