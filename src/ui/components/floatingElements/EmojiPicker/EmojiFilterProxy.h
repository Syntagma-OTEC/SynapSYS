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

#include <QSortFilterProxyModel>
#include <QString>

class EmojiFilterProxy : public QSortFilterProxyModel {
    Q_OBJECT

public:
    explicit EmojiFilterProxy(QObject *parent = nullptr);

    /**
     * @brief Sets the active category filter. Pass an empty string to show all categories.
     */
    void setCategory(const QString &category);

    /**
     * @brief Sets the active search filter, matched case-insensitively against shortcode.
     */
    void setSearchText(const QString &text);

    /**
     * @brief Returns true if a non-empty search is currently active.
     */
    bool isSearching() const;

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;

private:
    QString activeCategory;
    QString activeSearch;
};