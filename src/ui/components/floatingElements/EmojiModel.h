/**
 * @file EmojiModel.h
 * @brief Flat list model holding all emojis, backed by a JSON dataset.
 * @author SashexSRB
 *
 * Expects a JSON array where each object describes one emoji. Field name
 * lookup is tolerant of a few common dataset conventions (e.g. unicode-emoji-json,
 * emojibase-data) so you are not locked to one exact schema:
 *
 *   glyph:      "emoji" | "char"
 *   shortcode:  "shortcode" | "slug" | "name"
 *   category:   "group" | "category" | "cName"
 *
 * Example entry (unicode-emoji-json style):
 * { "emoji": "😀", "name": "grinning face", "slug": "grinning-face", "group": "Smileys & Emotion" }
 */

#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

class EmojiModel : public QAbstractListModel {
    Q_OBJECT

public:
    /**
     * @brief Custom data roles exposed by this model.
     */
    enum Roles {
        GlyphRole = Qt::UserRole + 1, ///< The actual Unicode emoji character(s).
        ShortcodeRole,                ///< Searchable text label, e.g. "grinning-face".
        CategoryRole                  ///< Category/group name, e.g. "Smileys & Emotion".
    };

    explicit EmojiModel(QObject *parent = nullptr);

    /**
     * @brief Loads and parses emoji entries from a Qt resource path.
     * @param resourcePath Path such as ":/jsonResources/assets/emojis.json".
     * @return true on success, false if the file could not be read or parsed.
     */
    bool loadFromJsonResource(const QString &resourcePath);

    // QAbstractListModel interface
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    /**
     * @brief Returns all categories in first-seen (dataset) order, without duplicates.
     */
    QStringList orderedCategories() const;

    /**
     * @brief Returns a representative glyph for a category, used to render tab icons.
     * @param category Category name.
     * @return The first glyph encountered belonging to that category, or empty string.
     */
    QString representativeGlyph(const QString &category) const;

private:
    struct Entry {
        QString glyph;
        QString shortcode;
        QString category;
    };

    static QString firstNonEmpty(const class QJsonObject &obj, const QStringList &keys);

    QVector<Entry> entries;
    QStringList categoryOrder;
    QHash<QString, QString> categoryRepresentative;
};