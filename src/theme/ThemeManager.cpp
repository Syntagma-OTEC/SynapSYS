#include "ThemeManager.h"
#include "Typography.h"
#include "DisplayPrefs.h"
#include "ThemeColors.h"
#include "src/platform/AppPaths.h"
#include "src/content/TextSanitize.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QFont>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryDir>
#include <QWidget>
#include <QDebug>

#include <algorithm>
#include <cmath>

using synapsys::utils::appDataDir;
using synapsys::theme::ThemeManager;
using synapsys::theme::ThemeInfo;
using synapsys::theme::ThemeFile;
using synapsys::theme::ThemeKind;

namespace {
    const QRegularExpression kHexColorRE(R"(^#[0-9A-Fa-f]{6}([0-9A-Fa-f]{2})?$)");

    constexpr auto kFallBackPaletteResource = ":/style/assets/themes/fallback-palette.ini";
    constexpr auto kLightPaletteResource    = ":/style/assets/themes/light-palette.ini";
    constexpr auto kTemplateResource        = ":/style/assets/themes/template.qss";

    /** @brief How far in from the left edge of a spin box its number starts, in pixels. */
    constexpr int kSpinTextInset = 8;

    /** @brief The longest theme name shown in the menu. */
    constexpr qsizetype kThemeNameMax = 48;

    /**
     * @brief A theme file's contents, or nothing if it cannot be read or is far too large.
     * @param path The file, on disk or in the resources.
     */
    QByteArray readThemeText(const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return {};
        if (file.size() > ThemeManager::kMaxThemeFileBytes) {
            qWarning() << "Ignoring theme file over" << ThemeManager::kMaxThemeFileBytes << "bytes:" << path;
            return {};
        }

        // Read no more than the cap even if the size lied, as a pipe's would.
        const QByteArray text = file.read(ThemeManager::kMaxThemeFileBytes + 1);
        return text.size() > ThemeManager::kMaxThemeFileBytes ? QByteArray() : text;
    }
}

ThemeManager::ThemeManager(QObject* parent) : QObject(parent) {}

ThemeManager::~ThemeManager() = default;

bool ThemeManager::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Polish) {
        if (auto* spin = qobject_cast<QAbstractSpinBox*>(watched)) {
            if (QLineEdit* edit = spin->findChild<QLineEdit*>(QString(), Qt::FindDirectChildrenOnly)) edit->setTextMargins(kSpinTextInset, 0, 0, 0);
        }
    }

    return QObject::eventFilter(watched, event);
}

void ThemeManager::initialize() {
    qApp->installEventFilter(this);

    // A new text size resizes everything at once.
    textScale_ = DisplayPrefs::instance().textScale();
    connect(&DisplayPrefs::instance(), &DisplayPrefs::textScaleChanged, this, &ThemeManager::applyTextScale);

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
    const bool existed = dir.exists();

    // The owner's alone, and tightened if something else made it open.
    synapsys::utils::makePrivateDir(dir.absolutePath());
    if (!existed) return;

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
    const ThemeFile file = readThemeFile(QString::fromLatin1(kFallBackPaletteResource));
    for (auto it = file.colors.cbegin(); it != file.colors.cend(); ++it) {
        if (isValidHexColor(it.value())) {
            fallbackPalette_.insert(it.key(), it.value());
        } else {
            // Should not happen for bundled resource. Indicates packaging bug.
            qWarning() << "Invalid hex in bundled fallback palette for role " << it.key();
        }
    }
}

bool ThemeManager::isValidHexColor(const QString& value) {
    return kHexColorRE.match(value).hasMatch();
}

ThemeFile ThemeManager::readThemeFile(const QString& path) {
    return parseThemeFile(readThemeText(path));
}

ThemeFile ThemeManager::parseThemeFile(const QByteArray& text) {
    ThemeFile out;
    QString section;
    for (const QByteArray& raw : text.split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char(';')) || line.startsWith(QLatin1Char('#'))) continue;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            section = line.mid(1, line.size() - 2).trimmed();
            continue;
        }

        const qsizetype eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) continue;
        const QString key = line.left(eq).trimmed();
        QString value = line.mid(eq + 1).trimmed();
        if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
            value = value.mid(1, value.size() - 2);

        // What QSettings would decode into a type: never taken as text either.
        if (value.startsWith(QLatin1Char('@'))) continue;

        if (section == QLatin1String("Theme") && key == QLatin1String("Name")) out.name = value;
        else if (section == QLatin1String("Colors")) out.colors.insert(key, value);
    }

    return out;
}

QHash<QString,QString> ThemeManager::loadPalette(const QString& iniPath, QString* outDisplayName) const {
    // Every role starts pre-filled from the fallback so a theme with gaps (or corrupted/partial file) always resolves to something coherent.
    QHash<QString, QString> palette = fallbackPalette_;

    const ThemeFile file = readThemeFile(iniPath);
    // Shown in the theme menu: one line, nothing invisible, not too long.
    if (outDisplayName) *outDisplayName = synapsys::text::displayName(file.name, kThemeNameMax);

    for (auto it = file.colors.cbegin(); it != file.colors.cend(); ++it) {
        if (!fallbackPalette_.contains(it.key())) continue;

        if (isValidHexColor(it.value())) {
            palette.insert(it.key(), it.value());
        } else {
            qWarning() << "Ignoring invalid color for role" << it.key() << "in" << iniPath
                      << "(expected #RRGGBB or #AARRGGBB, got:" << it.value() << ") — using fallback";
        }
    }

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

    // Over a wallpaper, hovering and picking tint what is under them instead of painting the panel's colour.
    if (seeThrough_) {
        const QColor panel(palette.value(QStringLiteral("bg-panel")));
        const QColor hover(palette.value(QStringLiteral("hover-surface")));
        if (panel.isValid() && hover.isValid()) qss.replace(QStringLiteral("@hover-surface@"), tintBetween(panel, hover));
    }

    for (auto it = palette.cbegin(); it != palette.cend(); ++it) {
        qss.replace("@" + it.key() + "@", it.value());
    }

    // Text by its style, never a size of its own (Typography.h); scaled with the rest below.
    QHash<QString, QString> type;
    addTypographyTokens(type);
    for (auto it = type.cbegin(); it != type.cend(); ++it) qss.replace("@" + it.key() + "@", it.value());

    return scaleTextSizes(qss, DisplayPrefs::instance().textScale());
}

void ThemeManager::setSeeThrough(bool seeThrough) {
    if (seeThrough == seeThrough_) return;
    seeThrough_ = seeThrough;
    if (!currentThemeId_.isEmpty()) applyTheme(currentThemeId_);
}

QString ThemeManager::tintBetween(const QColor& over, const QColor& target) {
    // White lightens, black darkens; how much is how far the target is from the colour towards it.
    const bool lighten = target.lightnessF() >= over.lightnessF();
    const int to = lighten ? 255 : 0;
    double alpha = 0;
    for (const auto [from, want] : { std::pair{ over.red(), target.red() }, std::pair{ over.green(), target.green() },
                                     std::pair{ over.blue(), target.blue() } }) {
        if (to != from) alpha = std::max(alpha, double(want - from) / double(to - from));
    }
    alpha = std::clamp(alpha, 0.0, 1.0);
    return QStringLiteral("rgba(%1, %1, %1, %2)").arg(to).arg(qRound(alpha * 255));
}

void ThemeManager::applyTextScale(int percent) {
    if (textScale_ <= 0 || percent == textScale_) return;
    const double ratio = double(percent) / textScale_;
    textScale_ = percent;

    // Fonts set by hand on a widget keep their size whatever the app's is: each is resized by the same ratio.
    for (QWidget* widget : QApplication::allWidgets()) {
        if (!(widget->font().resolveMask() & QFont::SizeResolved)) continue;
        QFont f = widget->font();
        if (f.pixelSize() > 0) f.setPixelSize(std::max(1, int(std::lround(f.pixelSize() * ratio))));
        else f.setPointSizeF(f.pointSizeF() * ratio);
        widget->setFont(f);
    }

    QFont app = QApplication::font();
    app.setPointSizeF(app.pointSizeF() * ratio);
    QApplication::setFont(app);

    // The stylesheet's sizes are rendered for the text size.
    applyTheme(currentThemeId_);
}

QString ThemeManager::scaleTextSizes(const QString& qss, int percent) {
    if (percent == 100) return qss;

    // Text and the heights held for it grow together; padding and margins stay as they are.
    static const QRegularExpression size(QStringLiteral("((?:font-size|min-height|max-height|(?<![-\\w])height)\\s*:\\s*)(\\d+)px"));
    QString out;
    out.reserve(qss.size());
    qsizetype last = 0;
    for (auto it = size.globalMatch(qss); it.hasNext();) {
        const QRegularExpressionMatch m = it.next();
        out += QStringView(qss).mid(last, m.capturedStart() - last);
        out += m.captured(1);
        out += QString::number(std::max(1L, std::lround(m.captured(2).toInt() * percent / 100.0)));
        out += QLatin1String("px");
        last = m.capturedEnd();
    }
    out += QStringView(qss).mid(last);
    return out;
}

QString ThemeManager::markPath(const QString& kind, const QString& colour) const {
    if (!isValidHexColor(colour)) return QString();
    if (!marks_) marks_ = std::make_unique<QTemporaryDir>();
    if (!marks_->isValid()) return QString();

    // Named by the colour: Qt keeps a picture by its path, so a mark in a new
    // colour has to be a new file.
    const QString path = marks_->filePath(kind + QLatin1Char('-') + colour.mid(1).toLower() + QStringLiteral(".svg"));
    if (QFileInfo::exists(path)) return path;

    // SVG takes the colour and its opacity apart. Eight digits are #AARRGGBB,
    // as Qt and ThemeColors read them, so the mark matches what is drawn beside it.
    const bool alpha = colour.size() == 9;
    const QString rgb = alpha ? QLatin1Char('#') + colour.mid(3, 6) : colour;
    const QString opacity = alpha
        ? QString::number(colour.mid(1, 2).toInt(nullptr, 16) / 255.0, 'f', 3) : QStringLiteral("1");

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
