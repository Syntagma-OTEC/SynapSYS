/**
 * @file EmojiModel.h
 * @brief Flat list model holding all emojis, backed by a JSON dataset.
 * @author SashexSRB
 *
 * Expects a JSON array of objects. Field lookup is tolerant of a few common
 * dataset conventions, so the schema is not fixed to one source:
 *
 *   glyph:      "emoji" | "char"
 *   shortcode:  "shortcode" | "slug" | "name"
 *   category:   "group" | "category" | "cName"
 */

#pragma once

#include <QAbstractListModel>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

/**
 * @class EmojiModel
 * @brief Every emoji in the dataset, as a flat list.
 */
class EmojiModel : public QAbstractListModel {
    Q_OBJECT

public:
    /** @brief Data roles exposed by this model. */
    enum Roles {
        GlyphRole = Qt::UserRole + 1, ///< The actual Unicode emoji character(s).
        ShortcodeRole,                ///< Searchable text label, e.g. "grinning-face".
        CategoryRole,                 ///< Category/group name, e.g. "Smileys & Emotion".
        KeywordsRole                  ///< Every name it goes by, the shortcode first, for searching.
    };

    /**
     * @brief Builds an empty model.
     * @param parent Qt parent object.
     */
    explicit EmojiModel(QObject *parent = nullptr);

    /**
     * @brief Loads and parses emoji entries from a Qt resource path.
     * @param resourcePath Path such as ":/jsonResources/assets/emojis.json".
     * @return true on success, false if the file could not be read or parsed.
     */
    bool loadFromJsonResource(const QString &resourcePath);

    /**
     * @brief How many emojis the model holds.
     * @param parent Unused; the model is flat.
     * @return The row count.
     */
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;

    /**
     * @brief The data for one emoji and role.
     * @param index The emoji wanted.
     * @param role The data role wanted.
     * @return The value, or an invalid variant.
     */
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    /**
     * @brief Names for this model's custom roles.
     * @return Role id to name.
     */
    QHash<int, QByteArray> roleNames() const override;

    /**
     * @brief Every category, without duplicates.
     * @return The names, in the order the dataset first used them.
     */
    QStringList orderedCategories() const;

    /**
     * @brief A glyph standing in for one category, used as its tab icon.
     * @param category The category to represent.
     * @return Its first glyph, or empty if the category is unknown.
     */
    QString representativeGlyph(const QString &category) const;

private:
    /**
     * @struct Entry
     * @brief One emoji as the model holds it.
     */
    struct Entry {
        QString glyph;     ///< The Unicode character or characters.
        QString shortcode; ///< Searchable label, such as "grinning-face".
        QString category;  ///< The group it belongs to.
        QStringList keywords; ///< Every name it goes by, the shortcode first.
    };

    /**
     * @brief The first of several possible field names that has a value.
     * @param obj The JSON object to read.
     * @param keys The field names to try, in order.
     * @return The first non-empty value, or empty if none matched.
     */
    static QString firstNonEmpty(const class QJsonObject &obj, const QStringList &keys);

    /** @brief Every emoji, in dataset order. */
    QVector<Entry> entries;

    /** @brief Category names, in the order they were first seen. */
    QStringList categoryOrder;

    /** @brief The glyph standing in for each category. */
    QHash<QString, QString> categoryRepresentative;
};