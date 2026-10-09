#include "UsersTreeModel.h"
#include <algorithm>
#include <QDateTime>
#include <QJsonDocument>

using namespace synapsys::model;

UsersTreeModel::UsersTreeModel(QObject* parent) : QStandardItemModel(parent) {
    setColumnCount(1);
    rebuild();
}

QStandardItem *UsersTreeModel::makeCategory(const QString &label) {
    auto* item = new QStandardItem(label);
    item->setEditable(false);
    item->setSelectable(false);
    item->setData(label, GroupNameRole);
    return item;
}

void UsersTreeModel::setRoles(const QVector<RoleDef>& roles) {
    roles_ = roles;
    lastSignature_ = 0;
    rebuild();
}

QModelIndex UsersTreeModel::indexOfUser(quint64 userId) const {
    // A member is under one group only; a few hundred rows at most, walked once.
    for (int g = 0; g < rowCount(); ++g) {
        const QStandardItem* group = item(g);
        for (int r = 0; r < group->rowCount(); ++r)
            if (group->child(r)->data(UserIdRole).toULongLong() == userId) return group->child(r)->index();
    }
    return {};
}

QColor UsersTreeModel::colorFor(const QVector<quint64>& held) const {
    const bool owner = held.contains(kOwnerRoleId);
    int bestPosition = -1;
    QColor best;

    for (const RoleDef& r : roles_) {
        if (r.color == 0) continue;
        if (!(held.contains(r.id) || (owner && r.isOwner()))) continue;
        if (r.position > bestPosition) { bestPosition = r.position; best = QColor::fromRgb(r.color); }
    }
    return best;
}

QStandardItem* UsersTreeModel::groupFor(const QVector<quint64>& held) const {
    // Highest hoisted role wins; roles_ is not trusted to be ordered.
    int bestPosition = -1;
    QStandardItem* best = nullptr;

    for (auto it = groups_.constBegin(); it != groups_.constEnd(); ++it) {
        if (it.key() == kEveryoneRoleId || !held.contains(it.key())) continue;
        for (const RoleDef& r : roles_) {
            if (r.id == it.key() && r.position > bestPosition) { bestPosition = r.position; best = it.value(); }
        }
    }
    return best ? best : groups_.value(kEveryoneRoleId);
}

void UsersTreeModel::rebuild() {
    clear();
    setColumnCount(1);
    groups_.clear();

    QVector<RoleDef> hoisted;
    for (const RoleDef& r : roles_)
        if (r.hoist && !r.isEveryone()) hoisted.append(r);
    std::sort(hoisted.begin(), hoisted.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    for (const RoleDef& r : hoisted) {
        QStandardItem* group = makeCategory(r.name);
        groups_.insert(r.id, group);
        appendRow(group);
    }

    QStandardItem* online = makeCategory(tr("label.groupOnline"));
    groups_.insert(kEveryoneRoleId, online);
    appendRow(online);
    offline_ = makeCategory(tr("label.groupOffline"));
    appendRow(offline_);

    if (!lastRoster_.isEmpty()) updateFromJson(lastRoster_);
    else emit treeRebuilt();
}

void UsersTreeModel::updateCategoryLabel(QStandardItem* category, const QString& baseLabel) {
    const int count = category->rowCount();
    category->setText(count > 0
        // One call: a role named "%1" must not swallow the count.
        ? QStringLiteral("%1 - %2").arg(baseLabel, QString::number(count))
        : baseLabel);
}

void UsersTreeModel::addUserRow(const QJsonObject& u, UserStatus status) {
    QString username = u["username"].toString();
    if (username.isEmpty()) return;

    QVector<quint64> held;
    for (const QJsonValue& v : u["roles"].toArray()) {
        const quint64 id = v.toString().toULongLong();
        if (id != 0) held.append(id);
    }

    // Shown by the name they chose, known by their username.
    const QString displayName = u["displayName"].toString();
    const QString shown = displayName.isEmpty() ? username : displayName;

    auto* item = new QStandardItem(shown);
    item->setEditable(false);
    item->setSelectable(false);
    item->setData(username, UsernameRole);
    item->setData(displayName, DisplayNameRole);
    item->setData(shown, ShownNameRole);
    item->setData(u["profilePicture"].toString(), AvatarBase64Role);
    item->setData(u["avatarHash"].toString(), AvatarHashRole);
    item->setData(static_cast<int>(status), StatusRole);
    item->setData(u["userId"].toString().toLongLong(), UserIdRole);
    item->setData(u["dmMailboxOn"].toBool(true), MailboxEnabledRole);
    item->setData(colorFor(held), RoleColorRole);
    item->setData(QVariant::fromValue(held), RoleIdsRole);
    item->setData(u["bio"].toString(), BioRole);
    item->setData(u["customStatus"].toString(), CustomStatusRole);
    item->setData(u["bannerHash"].toString(), BannerHashRole);
    item->setData(QDateTime::fromString(u["createdAt"].toString(), Qt::ISODate), CreatedAtRole);
    item->setData(u["timedOutUntil"].toString().toLongLong(), TimedOutUntilRole);

    // Roles group only who is there to see; everyone else is simply offline.
    (isPresent(status) ? groupFor(held) : offline_)->appendRow(item);
}

void UsersTreeModel::sortCategoryChildren(QStandardItem* category) {
    QList<QStandardItem*> rows;
    while (category->rowCount() > 0)
        rows.append(category->takeRow(0).first());

    std::sort(rows.begin(), rows.end(), [](QStandardItem* a, QStandardItem* b) {
        // Idle and Do Not Disturb are among the present, not after them.
        auto rank = [](QStandardItem* i) {
            const auto s = static_cast<UserStatus>(i->data(StatusRole).toInt());
            return isPresent(s) ? 0 : s == UserStatus::Offline ? 1 : 2;
        };

        const int sa = rank(a), sb = rank(b);
        if (sa != sb) return sa < sb;
        // In the order names are read, then by username where two are shown alike.
        const int shown = a->data(ShownNameRole).toString().compare(b->data(ShownNameRole).toString(), Qt::CaseInsensitive);
        if (shown != 0) return shown < 0;
        return a->data(UsernameRole).toString().compare(b->data(UsernameRole).toString(), Qt::CaseInsensitive) < 0;
    });

    for (auto* item : rows)
        category->appendRow(item);
}

void UsersTreeModel::updateFromJson(const QJsonObject &obj) {
    QByteArray raw = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    for (const RoleDef& r : roles_) raw += QJsonDocument(r.toJson()).toJson(QJsonDocument::Compact);
    const size_t signature = qHash(raw);
    if (signature == lastSignature_) return; // roster and roles unchanged since last update
    lastSignature_ = signature;
    lastRoster_ = obj;

    for (QStandardItem* group : std::as_const(groups_))
        group->removeRows(0, group->rowCount());
    offline_->removeRows(0, offline_->rowCount());

    for (const auto& v : obj["activeUsers"].toArray()) {
        if (!v.isObject()) continue;

        const QJsonObject u = v.toObject();
        const QString presence = u["presence"].toString();
        addUserRow(u, presence == QLatin1String("idle") ? UserStatus::Idle
                    : presence == QLatin1String("dnd")  ? UserStatus::DoNotDisturb
                                                        : UserStatus::Online);
    }

    for (const auto& v : obj["inactiveUsers"].toArray()) {
        if (!v.isObject()) continue;

        QJsonObject u = v.toObject();
        bool stillActive = u["isActive"].toBool(true);
        addUserRow(u, stillActive ? UserStatus::Offline : UserStatus::Banned);
    }

    for (auto it = groups_.constBegin(); it != groups_.constEnd(); ++it) {
        sortCategoryChildren(it.value());

        QString label = tr("label.groupOnline");
        for (const RoleDef& r : roles_) if (r.id == it.key() && !r.isEveryone()) label = r.name;
        updateCategoryLabel(it.value(), label);
    }

    sortCategoryChildren(offline_);
    updateCategoryLabel(offline_, tr("label.groupOffline"));

    emit treeRebuilt();
}
