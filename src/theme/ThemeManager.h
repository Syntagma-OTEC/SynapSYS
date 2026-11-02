/**
 * @file ThemeManager.h
 * @brief Discovers, validates, and applies built-in and user-defined themes.
 * @author SashexSRB
 *
 * Every theme is a palette rendered through the one embedded template.qss,
 * its @role@ tokens substituted with the palette's hex values. A built-in
 * theme's palette ships in resources.qrc; a user-defined one is an .ini file
 * in the user themes directory. The marks inside checked checkboxes and radio
 * buttons are pictures, which a stylesheet cannot colour; they are written in
 * the palette's colours to a folder that lasts as long as the application,
 * and the template names them through @check-mark@ and the like.
 *
 * User theme files are untrusted input. They are read by a small parser of
 * their own, not QSettings, which would decode "@Variant(...)" values into
 * arbitrary Qt types; a file over kMaxThemeFileBytes is not read at all.
 * Every color is validated as a strict #RRGGBB or #AARRGGBB hex string, the
 * way Qt and ThemeColors read one, before being spliced into the stylesheet,
 * and any missing or invalid role falls back to the bundled dark palette.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QHash>
#include <QVector>

#include <memory>

class QTemporaryDir;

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
     * @struct ThemeFile
     * @brief What a theme file holds, as read: its name and its colours, unchecked.
     */
    struct ThemeFile {
        QString                 name;   ///< [Theme] Name, as written; empty for none.
        QHash<QString, QString> colors; ///< [Colors], role to value, as written.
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

        /** @brief Removes the marks written for the themes applied. */
        ~ThemeManager() override;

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
         * @brief Scales a stylesheet's text sizes, and the heights held for text, to a text size.
         * @param qss The rendered stylesheet.
         * @param percent The text size; 100 leaves it as it is.
         * @return The stylesheet with every font-size, height, min-height and max-height in px scaled.
         */
        static QString scaleTextSizes(const QString& qss, int percent);

        /**
         * @brief Resizes every font for a new text size: the app's, the stylesheet's, and those set by hand.
         *
         * Follows DisplayPrefs::textScaleChanged from initialize() on.
         */
        void applyTextScale(int percent);

        /**
         * @brief Hover and selection colours as a tint over whatever lies under them, while a wallpaper shows.
         *
         * Over a see-through panel a solid hover colour reads as a patch of the panel's own colour; a tint
         * keeps the wallpaper showing through it. Without a wallpaper the colours are the theme's own.
         *
         * @param seeThrough Whether a wallpaper shows.
         */
        void setSeeThrough(bool seeThrough);

        /**
         * @brief The tint that turns one colour into another when laid over it: white to lighten, black to darken.
         * @param over The colour it is laid over.
         * @param target The colour it should make there.
         * @return The tint, as an rgba() the stylesheet takes.
         */
        static QString tintBetween(const QColor& over, const QColor& target);

        /**
         * @brief Where user-defined themes are read from.
         * @return Absolute path to the user themes directory.
         */
        static QString userThemesDirPath();

        /** @brief The largest theme file read; a palette is a few hundred bytes. */
        static constexpr qint64 kMaxThemeFileBytes = 64 * 1024;

        /**
         * @brief Reads a theme file's text: [Theme] Name and the [Colors] section.
         *
         * Line by line, "key=value", ';' and '#' starting a comment. Nothing is
         * decoded: a value that starts with '@', which QSettings would turn into
         * a Qt type, is left out, and so is everything outside those two sections.
         *
         * @param text The file's contents.
         * @return What it holds; values are not yet checked as colours.
         */
        static ThemeFile parseThemeFile(const QByteArray& text);

        /**
         * @brief Reads a theme file from disk or the resources, as parseThemeFile() reads text.
         * @param path The file.
         * @return What it holds; nothing for a file that cannot be read or is over kMaxThemeFileBytes.
         */
        static ThemeFile readThemeFile(const QString& path);

        /**
         * @brief Whether a palette value is safe to splice into the stylesheet.
         * @param value The value read from the file.
         * @return true if it is a strict #RRGGBB or #AARRGGBB string.
         */
        static bool isValidHexColor(const QString& value);

    signals:
        /**
         * @brief A different theme was applied.
         * @param id The theme now in use.
         */
        void themeChanged(const QString& id);

    protected:
        /**
         * @brief Gives every spin box's typed number a margin on its left.
         *
         * The style sheet's padding does not reach the number: it would sit on the box's edge.
         */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief Where the theme choice is persisted. */
        static constexpr auto kSettingsKey = "ui/selectedTheme";

        /** @brief Every theme discovered by initialize(). */
        QVector<ThemeInfo> themes_;

        /** @brief The bundled dark palette, used for any role a theme omits. */
        QHash<QString, QString> fallbackPalette_;

        /** @brief See setSeeThrough(). */
        bool seeThrough_ = false;

        /** @brief Identifier of the theme currently applied. */
        QString currentThemeId_;

        /** @brief The text size the fonts are at now, in percent. */
        int textScale_ = 100;

        /** @brief Adds the themes shipped in resources.qrc to @ref themes_. */
        void registerBuiltInThemes();

        /** @brief Adds every readable .ini in the user themes directory. */
        void scanUserThemes();

        /** @brief Reads the bundled dark palette into @ref fallbackPalette_; also the built-in dark theme's own. */
        void loadFallbackPalette();

        /**
         * @brief Renders a shipped theme's palette through the template and applies it.
         * @param info The theme to apply.
         * @return false if the template could not be read.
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
         * @brief Substitutes a palette into the bundled template.
         * @param palette The roles to substitute, with fallbacks already applied.
         * @return The finished stylesheet.
         */
        QString renderTemplate(const QHash<QString, QString>& palette) const;

        /**
         * @brief Writes a mark in one colour, once, and says where it is.
         * @param kind "check" or "radio".
         * @param colour Its colour, a validated hex string; #AARRGGBB when it has eight digits.
         * @return The file's path, for a stylesheet's url(); empty if it could not be written.
         */
        QString markPath(const QString& kind, const QString& colour) const;

        /** @brief Where the marks are written; made the first time one is. */
        mutable std::unique_ptr<QTemporaryDir> marks_;

    };
}
