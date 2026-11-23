/**
 * @file EmojiShortcodeMap.h
 * @brief Shared lookup from emoji shortcode to glyph.
 * @author SashexSRB
 *
 * Loaded once from the emoji dataset and reused, since the composer consults it
 * on every keystroke that completes a `:shortcode:`.
 */

#pragma once

#include <QHash>
#include <QString>

/**
 * @class EmojiShortcodeMap
 * @brief Owns the process-wide shortcode table.
 */
class EmojiShortcodeMap {
public:
    /**
     * @brief The shared shortcode-to-glyph map, loading it on first use.
     * @param jsonResourcePath Qt resource path to the emoji dataset JSON.
     * @return The map, valid for the life of the process.
     */
    static const QHash<QString, QString>& instance(
        QString jsonResourcePath = defaultResourcePath());

private:
    /**
     * @brief Parses the dataset into a shortcode table.
     * @param jsonResourcePath Qt resource path to the emoji dataset JSON.
     * @return The map, empty if the file could not be read or parsed.
     */
    static QHash<QString, QString> load(const QString &jsonResourcePath);

    /**
     * @brief Where the dataset lives when the caller does not say.
     * @return The Qt resource path.
     */
    static QString defaultResourcePath();
};
