#include "ChannelViewersProxy.h"

#include "src/ui/components/models/UsersTreeModel.h"

#include "src/network/BlockedUsers.h"

#include <QJsonArray>

ChannelViewersProxy::ChannelViewersProxy(QObject* parent) : FilterProxyModel(parent) {
    // Someone blocked leaves the list at once, and comes back the moment they are unblocked.
    connect(&synapsys::network::BlockedUsers::instance(), &synapsys::network::BlockedUsers::changed, this, [this] {
        changeRowFilter([] {});
        if (rowCount() > 0) emit dataChanged(index(0, 0), index(rowCount() - 1, 0), { Qt::DisplayRole });
    });
}

ChannelViewersProxy::Filter ChannelViewersProxy::Filter::fromAnswer(const QJsonObject& answer) {
    Filter filter;
    if (answer.contains(QLatin1String("error")) || answer.value(QLatin1String("all")).toBool()) return filter;

    // Whichever list is the shorter one: who sees it, or who does not.
    const bool viewers = answer.value(QLatin1String("viewers")).isArray();
    const bool hidden  = answer.value(QLatin1String("hidden")).isArray();
    if (viewers == hidden) return filter;

    filter.mode = viewers ? Mode::Viewers : Mode::Hidden;
    for (const QJsonValue& v : answer.value(QLatin1String(viewers ? "viewers" : "hidden")).toArray()) {
        const quint64 id = v.toString().toULongLong();
        if (id != 0) filter.ids.insert(id);
    }
    return filter;
}

void ChannelViewersProxy::setFilter(const Filter& filter) {
    if (filter == filter_) return;

    changeRowFilter([this, &filter] { filter_ = filter; });

    // The headings count what is shown, which just changed.
    if (rowCount() > 0) emit dataChanged(index(0, 0), index(rowCount() - 1, 0), { Qt::DisplayRole });
}

QVariant ChannelViewersProxy::data(const QModelIndex& index, int role) const {
    const bool narrowed = filter_.mode != Filter::Mode::All || !synapsys::network::BlockedUsers::instance().isEmpty();
    if (role != Qt::DisplayRole || !narrowed || !index.isValid() || index.parent().isValid())
        return FilterProxyModel::data(index, role);

    // As the model writes it, with the count of those shown here.
    const QString name = FilterProxyModel::data(index, UsersTreeModel::GroupNameRole).toString();
    const int shown = rowCount(index);
    return shown > 0 ? QStringLiteral("%1 — %2").arg(name, QString::number(shown)) : name;
}

bool ChannelViewersProxy::filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const {
    // The groups stay; the list hides those left empty.
    if (!sourceParent.isValid()) return true;

    const QModelIndex row = sourceModel()->index(sourceRow, 0, sourceParent);
    const quint64 userId = row.data(UsersTreeModel::UserIdRole).toULongLong();
    return filter_.shows(userId) && !synapsys::network::BlockedUsers::instance().contains(QString::number(userId));
}
