#include "EmojiModel.h"

#include <algorithm>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QDebug>

EmojiModel::EmojiModel(QObject *parent)
    : QAbstractListModel(parent) {
}

QString EmojiModel::firstNonEmpty(const QJsonObject &obj, const QStringList &keys) {
    for (const QString &key : keys) {
        const QString v = obj.value(key).toString();
        if (!v.isEmpty())
            return v;
    }
    return QString();
}

bool EmojiModel::loadFromJsonResource(const QString &resourcePath) {
    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "EmojiModel: could not open" << resourcePath;
        return false;
    }

    const QByteArray bytes = file.readAll();
    file.close();

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) {
        qWarning() << "EmojiModel: JSON parse error:" << err.errorString();
        return false;
    }

    beginResetModel();
    entries.clear();
    categoryOrder.clear();
    categoryRepresentative.clear();

    QSet<QString> seenCategories;

    const QJsonArray arr = doc.array();
    entries.reserve(arr.size());

    for (const QJsonValue &val : arr) {
        if (!val.isObject())
            continue;
        const QJsonObject obj = val.toObject();

        Entry e;
        e.glyph = firstNonEmpty(obj, {"emoji", "char", "glyph"});
        e.shortcode = firstNonEmpty(obj, {"shortcode", "slug", "name"});
        e.category = firstNonEmpty(obj, {"group", "category", "cName"});

        if (e.glyph.isEmpty())
            continue; // unusable without an actual glyph

        entries.append(e);

        if (!e.category.isEmpty() && !seenCategories.contains(e.category)) {
            seenCategories.insert(e.category);
            categoryOrder.append(e.category);
            categoryRepresentative.insert(e.category, e.glyph);
        }
    }

    endResetModel();
    return !entries.isEmpty();
}

int EmojiModel::rowCount(const QModelIndex &parent) const {
    if (parent.isValid())
        return 0;
    return entries.size();
}

QVariant EmojiModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= entries.size())
        return QVariant();

    const Entry &e = entries.at(index.row());

    switch (role) {
        case GlyphRole:
            return e.glyph;
        case ShortcodeRole:
            return e.shortcode;
        case CategoryRole:
            return e.category;
        case CustomIdRole:
            return e.customId;
        case StickerRole:
            return e.sticker;
        case Qt::ToolTipRole:
            return e.shortcode;
        default:
            return QVariant();
    }
}

QHash<int, QByteArray> EmojiModel::roleNames() const {
    QHash<int, QByteArray> roles;
    roles[GlyphRole] = "glyph";
    roles[ShortcodeRole] = "shortcode";
    roles[CategoryRole] = "category";
    return roles;
}

void EmojiModel::setServerEmoji(const QVector<QPair<quint64, QString>> &emoji, const QString &category) {
    beginResetModel();
    QString previous;
    for (const Entry &e : std::as_const(entries))
        if (e.customId != 0) { previous = e.category; break; }
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry &e) { return e.customId != 0 && !e.sticker; }), entries.end());
    if (!previous.isEmpty()) categoryOrder.removeAll(previous);
    QVector<Entry> mine;
    for (const auto &[id, name] : emoji) mine.append({ QString(), name, category, id, false });
    entries = mine + entries;
    if (!mine.isEmpty()) categoryOrder.prepend(category);
    endResetModel();
}

void EmojiModel::setServerStickers(const QVector<QPair<quint64, QString>> &stickers, const QString &category) {
    beginResetModel();
    QString previous;
    for (const Entry &e : std::as_const(entries))
        if (e.sticker) { previous = e.category; break; }
    entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Entry &e) { return e.sticker; }), entries.end());
    if (!previous.isEmpty()) categoryOrder.removeAll(previous);
    QVector<Entry> mine;
    for (const auto &[id, name] : stickers) mine.append({ QString(), name, category, id, true });
    // After the server's emoji, before the written ones.
    int at = 0;
    while (at < entries.size() && entries.at(at).customId != 0) ++at;
    for (int i = 0; i < mine.size(); ++i) entries.insert(at + i, mine.at(i));
    if (!mine.isEmpty()) {
        const bool emojiFirst = !entries.isEmpty() && entries.first().customId != 0 && !entries.first().sticker;
        categoryOrder.insert(emojiFirst ? 1 : 0, category);
    }
    endResetModel();
}

QStringList EmojiModel::orderedCategories() const {
    return categoryOrder;
}

QString EmojiModel::representativeGlyph(const QString &category) const {
    return categoryRepresentative.value(category);
}