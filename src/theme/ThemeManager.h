/**
 * @file ThemeManager.h
 * @brief Discovers, validates, and applies built-in and user-defined themes.
 * @author SashexSRB
 *
 * Every theme is a palette rendered through the one embedded template.qss,
 * its @role@ tokens substituted with the palette's hex values. A built-in
 * theme's palette ships in resources.qrc; a user-defined one is an .ini file
 * in the user themes directory.
 *
 * User theme files are untrusted input: every color is validated as a strict
 * #RRGGBB[AA] hex string before being spliced into the stylesheet, and any
 * missing or invalid role falls back to the bundled dark palette.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QHash>
#include <QVector>

namespace synapsys::theme {
    /** @brief Where a theme came from, which decides how it is applied. */
    enum class ThemeKind {
        BuiltIn,    ///< Palette shipped in resources.qrc.
        UserDefined ///< Palette .ini from the user themes directory.
    };

    /**
     * @struct ThemeInfo
     * @brief One theme the user can pick.
     */
    struct ThemeInfo {
        QString     id;          ///< Stable identifier, also what is persisted.
        QString     displayName; ///< Name shown in the theme menu.
        ThemeKind   kind = ThemeKind::UserDefined; ///< Which kind of theme this is.
        QString     sourcePath;  ///< Resource or file path the theme is read from.
    };

    /**
     * @class ThemeManager
     * @brief Finds the available themes and applies the user's choice.
     */
    class ThemeManager : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the manager without scanning anything yet.
         * @param parent Qt parent object.
         */
        explicit ThemeManager(QObject *parent = nullptr);

        /** @brief Scans for themes and applies the saved or default one. */
        void initialize();

        /**
         * @brief Every theme that was found.
         * @return Built-in themes first, then user-defined ones.
         */
        QVector<ThemeInfo> availableThemes() const { return themes_; }

        /**
         * @brief Applies a theme and persists the choice.
         * @param id The theme's identifier.
         * @return false if no such theme exists or it failed to render.
         */
        bool applyTheme(const QString& id);

        /**
         * @brief The theme currently applied.
         * @return Its identifier.
         */
        QString currentThemeId() const { return currentThemeId_; }

        /**
         * @brief Where user-defined themes are read from.
         * @return Absolute path to the user themes directory.
         */
        static QString userThemesDirPath();

    signals:
        /**
         * @brief A different theme was applied.
         * @param id The theme now in use.
         */
        void themeChanged(const QString& id);

    private:
        /** @brief Where the theme choice is persisted. */
        static constexpr auto kSettingsKey = "ui/selectedTheme";

        /** @brief Every theme discovered by initialize(). */
        QVector<ThemeInfo> themes_;

        /** @brief The bundled dark palette, used for any role a theme omits. */
        QHash<QString, QString> fallbackPalette_;

        /** @brief Identifier of the theme currently applied. */
        QString currentThemeId_;

        /** @brief Adds the themes shipped in resources.qrc to @ref themes_. */
        void registerBuiltInThemes();

        /** @brief Adds every readable .ini in the user themes directory. */
        void scanUserThemes();

        /** @brief Reads the bundled dark palette into @ref fallbackPalette_; also the built-in dark theme's own. */
        void loadFallbackPalette();

        /**
         * @brief Applies a shipped theme's QSS verbatim. becomes * @brief Renders a shipped theme's palette through the template and applies it.
         * @param info The theme to apply.
         * @return false if its stylesheet could not be read. becomes * @return false if the template could not be read.
         */
        bool applyBuiltIn(const ThemeInfo& info);

        /**
         * @brief Renders a palette through the template and applies it.
         * @param info The theme to apply.
         * @return false if its palette could not be read.
         */
        bool applyUserDefined(const ThemeInfo& info);

        /**
         * @brief Reads and validates a palette file.
         * @param iniPath The file to read.
         * @param outDisplayName Receives the theme's display name, if it has one.
         * @return The valid roles found; invalid ones are left out.
         */
        QHash<QString, QString> loadPalette(const QString& iniPath, QString* outDisplayName) const;

        /**
         * @brief Whether a palette value is safe to splice into the stylesheet.
         * @param value The value read from the file.
         * @return true if it is a strict #RRGGBB or #RRGGBBAA string.
         */
        static bool isValidHexColor(const QString& value);

        /**
         * @brief Substitutes a palette into the bundled template.
         * @param palette The roles to substitute, with fallbacks already applied.
         * @return The finished stylesheet.
         */
        QString renderTemplate(const QHash<QString, QString>& palette) const;

    };
}
