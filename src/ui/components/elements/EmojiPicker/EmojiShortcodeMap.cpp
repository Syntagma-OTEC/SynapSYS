#include "src/ui/components/elements/EmojiPicker/EmojiShortcodeMap.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QDebug>

namespace {

QString firstNonEmpty(const QJsonObject &obj, const QStringList &keys) {
    for (const QString &key : keys) {
        const QString v = obj.value(key).toString();
        if (!v.isEmpty())
            return v;
    }
    return QString();
}

// Returns the first array field found among `keys`, or an empty (null)
// QJsonArray if none of them exist / are arrays.
QJsonArray firstArray(const QJsonObject &obj, const QStringList &keys) {
    for (const QString &key : keys) {
        const QJsonValue v = obj.value(key);
        if (v.isArray())
            return v.toArray();
    }
    return QJsonArray();
}

QString normalizeKey(QString key) {
    key = key.toLower();
    key.replace(' ', '_');
    return key;
}

} // namespace

const QHash<QString, QString>& EmojiShortcodeMap::instance(QString jsonResourcePath) {
    static const QHash<QString, QString> map = load(jsonResourcePath);
    return map;
}

QHash<QString, QString> EmojiShortcodeMap::load(const QString &jsonResourcePath) {
    QHash<QString, QString> result;

    QFile file(jsonResourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "EmojiShortcodeMap: could not open" << jsonResourcePath;
        return result;
    }

    const QByteArray bytes = file.readAll();
    file.close();

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        qWarning() << "EmojiShortcodeMap: JSON parse error:" << err.errorString();
        return result;
    }

    for (const QJsonValue &val : doc.array()) {
        if (!val.isObject())
            continue;
        const QJsonObject obj = val.toObject();

        const QString glyph = firstNonEmpty(obj, {"emoji", "char", "glyph"});
        if (glyph.isEmpty())
            continue;

        // If the dataset provides multiple aliases per emoji (our own
        // "slugs" array, or emojibase's "shortcodes" array), register all
        // of them so ":smile:", ":grinning:", ":+1:", etc. can all resolve
        // to the same glyph.
        const QJsonArray aliasArray = firstArray(obj, {"slugs", "shortcodes"});
        if (!aliasArray.isEmpty()) {
            for (const QJsonValue &sc : aliasArray) {
                const QString key = normalizeKey(sc.toString());
                if (!key.isEmpty())
                    result.insert(key, glyph);
            }
            continue;
        }

        const QString shortcode = firstNonEmpty(obj, {"shortcode", "slug", "name"});
        if (!shortcode.isEmpty())
            result.insert(normalizeKey(shortcode), glyph);
    }

    return result;
}

QString EmojiShortcodeMap::defaultResourcePath() {
    return QStringLiteral(":/jsonResources/assets/emojis.json");
}