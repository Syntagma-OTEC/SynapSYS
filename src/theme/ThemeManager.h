/**
 * @file ThemeManager.h
 * @brief Discovers, validates, and applies built-in and user-defined themes.
 *
 * Two kinds of theme exist:
 *  - BuiltIn:      SynapSYS-Dark.qss / SynapSYS-Light.qss, full hand-authored
 *                   QSS shipped in resources.qrc. Applied directly, verbatim.
 *  - UserDefined:   a palette-only .ini file living in the user themes
 *                   directory. Applied by substituting @role@ tokens in the
 *                   embedded template.qss with the palette's hex values.
 *
 * User theme files are untrusted input: every color value is validated as a
 * strict #RRGGBB[AA] hex string before being spliced into the stylesheet.
 * Any missing or invalid role falls back to the bundled dark palette so a
 * theme always renders something sane, even a half-finished one.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QHash>
#include <QVector>

namespace synapsys::theme {
    enum class ThemeKind { BuiltIn, UserDefined };

    struct ThemeInfo {
        QString     id;
        QString     displayName;
        ThemeKind   kind = ThemeKind::UserDefined;
        QString     sourcePath;
    };

    class ThemeManager : public QObject {
        Q_OBJECT
    public:
        explicit ThemeManager(QObject *parent = nullptr);

        void initialize();

        QVector<ThemeInfo> availableThemes() const { return themes_; }
        bool applyTheme(const QString& id);
        QString currentThemeId() const { return currentThemeId_; }
        static QString userThemesDirPath();

    signals:
        void themeChanged(const QString& id);

    private:
        static constexpr auto kSettingsKey = "ui/selectedTheme";

        QVector<ThemeInfo> themes_;
        QHash<QString, QString> fallbackPalette_;
        QString currentThemeId_;

        void registerBuiltInThemes();
        void scanUserThemes();
        void loadFallbackPalette();

        bool applyBuiltIn(const ThemeInfo& info);
        bool applyUserDefined(const ThemeInfo& info);

        QHash<QString, QString> loadPalette(const QString& iniPath, QString* outDisplayName) const;
        static bool isValidHexColor(const QString& value);
        QString renderTemplate(const QHash<QString, QString>& palette) const;

    };
}
