#include "EmojiFilterProxy.h"
#include "src/ui/components/models/EmojiModel.h"

EmojiFilterProxy::EmojiFilterProxy(QObject *parent)
    : FilterProxyModel(parent) {
    setDynamicSortFilter(true);
}

void EmojiFilterProxy::setCategory(const QString &category) {
    if (activeCategory == category)
        return;

    changeRowFilter([&] { activeCategory = category; });
}

void EmojiFilterProxy::setSearchText(const QString &text) {
    const QString normalized = text.trimmed().toLower();
    if (activeSearch == normalized)
        return;

    changeRowFilter([&] { activeSearch = normalized; });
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