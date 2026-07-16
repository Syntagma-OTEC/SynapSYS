#pragma once

#include <QHash>
#include <QString>

class EmojiShortcodeMap {
public:
    /**
     * @brief Returns the shared shortcode-to-glyph map, loading it on first use.
     * @param jsonResourcePath Qt resource path to the emoji dataset JSON.
     */
    static const QHash<QString, QString>& instance(
        QString jsonResourcePath = defaultResourcePath());

private:
    static QHash<QString, QString> load(const QString &jsonResourcePath);
    static QString defaultResourcePath();
};