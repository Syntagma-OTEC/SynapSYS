/**
* @file EmojiFilterProxy.h
 * @brief Sort/filter proxy that filters the EmojiModel by category and/or search text.
 * @author SashexSRB
 *
 * When search text is non-empty it takes priority and matches across all
 * categories. When search text is empty, filtering falls back to the
 * currently selected category (or shows everything if no category is set).
 */

#pragma once

#include "src/ui/components/models/FilterProxyModel.h"

#include <QString>

/**
 * @class EmojiFilterProxy
 * @brief Narrows the emoji list to a category, or to a search across all of them.
 */
class EmojiFilterProxy : public FilterProxyModel {
    Q_OBJECT

public:
    /**
     * @brief Builds the proxy with no filter applied.
     * @param parent Qt parent object.
     */
    explicit EmojiFilterProxy(QObject *parent = nullptr);

    /**
     * @brief Sets the active category filter.
     * @param category The category to show, empty to show all of them.
     */
    void setCategory(const QString &category);

    /**
     * @brief Sets the active search filter, matched against the shortcode.
     * @param text The text to search for, empty to fall back to the category.
     */
    void setSearchText(const QString &text);

    /**
     * @brief Whether a search is narrowing the list.
     * @return true if the search text is not empty.
     */
    bool isSearching() const;

protected:
    /**
     * @brief Whether one emoji passes the current filter.
     * @param sourceRow The row in the source model.
     * @param sourceParent Its parent; always invalid, since the model is flat.
     * @return true to show the row.
     */
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    /** @brief The category being shown, empty for all of them. */
    QString activeCategory;

    /** @brief The search text, which takes priority over the category. */
    QString activeSearch;
};