#include "EmojiFilterProxy.h"
#include "src/ui/components/models/EmojiModel.h"

EmojiFilterProxy::EmojiFilterProxy(QObject *parent)
    : QSortFilterProxyModel(parent) {
    setDynamicSortFilter(true);
}

void EmojiFilterProxy::setCategory(const QString &category) {
    if (activeCategory == category)
        return;

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    beginFilterChange();
    activeCategory = category;
#ifdef _WIN32
    invalidateFilter();
#else
    endFilterChange();
#endif
#else
    activeCategory = category;
    invalidateFilter();
#endif
}

void EmojiFilterProxy::setSearchText(const QString &text) {
    const QString normalized = text.trimmed().toLower();
    if (activeSearch == normalized)
        return;

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    beginFilterChange();
    activeSearch = normalized;
#ifdef _WIN32
    invalidateFilter();
#else
    endFilterChange();
#endif
#else
    activeSearch = normalized;
    invalidateFilter();
#endif
}

bool EmojiFilterProxy::isSearching() const {
    return !activeSearch.isEmpty();
}

bool EmojiFilterProxy::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const {
    const QModelIndex idx = sourceModel()->index(sourceRow, 0, sourceParent);
    if (!idx.isValid())
        return false;

    if (!activeSearch.isEmpty()) {
        const QString shortcode = idx.data(EmojiModel::ShortcodeRole).toString().toLower();
        return shortcode.contains(activeSearch);
    }

    if (!activeCategory.isEmpty()) {
        return idx.data(EmojiModel::CategoryRole).toString() == activeCategory;
    }

    return true;
}