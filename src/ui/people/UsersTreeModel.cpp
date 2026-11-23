#include "UsersTreeModel.h"
#include <algorithm>
#include <QDateTime>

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
    rebuild();
}

QModelIndex UsersTreeModel::indexOfUser(quint64 userId) const {
    const QStandardItem* item = items_.value(userId);
    return item ? item->index() : QModelIndex();
}

UsersTreeModel::UserStatus UsersTreeModel::statusOf(const RosterMember& m) {
    if (!m.connected) return m.active ? UserStatus::Offline : UserStatus::Banned;
    if (m.presence == QLatin1String("idle")) return UserStatus::Idle;
    if (m.presence == QLatin1String("dnd")) return UserStatus::DoNotDisturb;
    return UserStatus::Online;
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
    quint64 best = kEveryoneRoleId;

    for (const quint64 id : held) {
        const auto it = hoistPosition_.constFind(id);
        if (it != hoistPosition_.constEnd() && *it > bestPosition) { bestPosition = *it; best = id; }
    }
    return groups_.value(best, groups_.value(kEveryoneRoleId));
}

QStandardItem* UsersTreeModel::targetGroup(const RosterMember& m) const {
    // Roles group only who is there to see; everyone else is simply offline.
    return isPresent(statusOf(m)) ? groupFor(m.roles) : offline_;
}

bool UsersTreeModel::listedBefore(const RosterMember& a, const RosterMember& b) {
    // Idle and Do Not Disturb are among the present, not after them.
    auto rank = [](const RosterMember& m) {
        const UserStatus s = statusOf(m);
        return isPresent(s) ? 0 : s == UserStatus::Offline ? 1 : 2;
    };

    const int ra = rank(a), rb = rank(b);
    if (ra != rb) return ra < rb;
    // In the order names are read, then by username where two are shown alike.
    const int shown = a.shownName().compare(b.shownName(), Qt::CaseInsensitive);
    if (shown != 0) return shown < 0;
    const int name = a.username.compare(b.username, Qt::CaseInsensitive);
    if (name != 0) return name < 0;
    return a.userId < b.userId;
}

const RosterMember* UsersTreeModel::memberOf(const QStandardItem* item) const {
    if (!item) return nullptr;
    const auto it = members_.constFind(item->data(UserIdRole).toULongLong());
    return it == members_.constEnd() ? nullptr : &*it;
}

int UsersTreeModel::insertionRow(const QStandardItem* group, const RosterMember& m) const {
    // The rows are kept in order, so the place is found by halving.
    int lo = 0, hi = group->rowCount();
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;
        const RosterMember* there = memberOf(group->child(mid));
        if (there && listedBefore(*there, m)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

void UsersTreeModel::fill(QStandardItem* item, const RosterMember& m) {
    // Shown by the name they chose, known by their username. setData() says
    // nothing for a value that did not change, so a presence change is one signal.
    const QString shown = m.shownName();
    item->setText(shown);
    item->setData(m.username, UsernameRole);
    item->setData(m.displayName, DisplayNameRole);
    item->setData(shown, ShownNameRole);
    item->setData(static_cast<int>(statusOf(m)), StatusRole);
    item->setData(static_cast<qlonglong>(m.userId), UserIdRole);
    item->setData(m.mailboxOn, MailboxEnabledRole);
    item->setData(colorFor(m.roles), RoleColorRole);
    item->setData(QVariant::fromValue(m.roles), RoleIdsRole);
    item->setData(m.bio, BioRole);
    item->setData(m.customStatus, CustomStatusRole);
    item->setData(m.bannerHash, BannerHashRole);
    item->setData(m.createdAt, CreatedAtRole);
    item->setData(m.timedOutUntil, TimedOutUntilRole);

    // The picture is read by its hash, so a new hash is a new picture.
    const QString before = item->data(AvatarHashRole).toString();
    item->setData(m.avatarHash, AvatarHashRole);
    if (before != m.avatarHash && item->model()) {
        const QModelIndex at = item->index();
        emit dataChanged(at, at, { AvatarBase64Role });
    }
}

QVariant UsersTreeModel::data(const QModelIndex& index, int role) const {
    if (role != AvatarBase64Role) return QStandardItemModel::data(index, role);

    // One set on the row itself wins; otherwise the store, which keeps the
    // image once for every row and view that shows it.
    const QString stored = QStandardItemModel::data(index, role).toString();
    if (!stored.isEmpty() || !pictureSource_) return stored;

    const QString hash = QStandardItemModel::data(index, AvatarHashRole).toString();
    return hash.isEmpty() ? QString() : pictureSource_(hash);
}

void UsersTreeModel::rebuild() {
    // Forgotten before clear() deletes them: whatever its reset reaches finds no row gone.
    items_.clear();
    groups_.clear();
    hoistPosition_.clear();
    offline_ = nullptr;
    clear();
    setColumnCount(1);

    QVector<RoleDef> hoisted;
    for (const RoleDef& r : roles_)
        if (r.hoist && !r.isEveryone()) hoisted.append(r);
    std::sort(hoisted.begin(), hoisted.end(), [](const RoleDef& a, const RoleDef& b) { return a.position > b.position; });

    for (const RoleDef& r : hoisted) {
        QStandardItem* group = makeCategory(r.name);
        groups_.insert(r.id, group);
        hoistPosition_.insert(r.id, r.position);
        appendRow(group);
    }

    QStandardItem* online = makeCategory(tr("label.groupOnline"));
    groups_.insert(kEveryoneRoleId, online);
    appendRow(online);
    offline_ = makeCategory(tr("label.groupOffline"));
    appendRow(offline_);

    // Each group filled in one go, in order, rather than a row at a time.
    QHash<QStandardItem*, QVector<const RosterMember*>> filed;
    for (const RosterMember& m : std::as_const(members_))
        if (!m.username.isEmpty()) filed[targetGroup(m)].append(&m);

    for (auto it = filed.begin(); it != filed.end(); ++it) {
        std::sort(it->begin(), it->end(), [](const RosterMember* a, const RosterMember* b) { return listedBefore(*a, *b); });

        QList<QStandardItem*> rows;
        rows.reserve(it->size());
        for (const RosterMember* m : std::as_const(*it)) {
            auto* item = new QStandardItem;
            item->setEditable(false);
            item->setSelectable(false);
            fill(item, *m);
            items_.insert(m->userId, item);
            rows.append(item);
        }
        it.key()->appendRows(rows);
    }

    for (int g = 0; g < rowCount(); ++g) updateCategoryLabel(item(g));
    emit treeRebuilt();
}

void UsersTreeModel::retranslate() {
    // Online and Offline are the app's words; the other groups are named by their roles.
    if (QStandardItem* online = groups_.value(kEveryoneRoleId)) {
        online->setData(tr("label.groupOnline"), GroupNameRole);
        updateCategoryLabel(online);
    }
    if (offline_) {
        offline_->setData(tr("label.groupOffline"), GroupNameRole);
        updateCategoryLabel(offline_);
    }
}

void UsersTreeModel::updateCategoryLabel(QStandardItem* category) {
    const QString baseLabel = category->data(GroupNameRole).toString();
    const int count = category->rowCount();
    category->setText(count > 0
        // One call: a role named "%1" must not swallow the count.
        ? QStringLiteral("%1 — %2").arg(baseLabel, QString::number(count))
        : baseLabel);
}

void UsersTreeModel::setRoster(const Roster& roster) {
    if (!rosterKnown_) {
        rosterKnown_ = true;
        members_ = roster;
        rebuild();
        return;
    }

    // A fresh roster on a reconnect mostly repeats what is shown.
    QVector<RosterMember> changed;
    QVector<quint64> removed;
    for (const RosterMember& m : roster) {
        const auto it = members_.constFind(m.userId);
        if (it == members_.constEnd() || *it != m) changed.append(m);
    }
    for (auto it = members_.constBegin(); it != members_.constEnd(); ++it)
        if (!roster.contains(it.key())) removed.append(it.key());

    applyChanges(changed, removed);
}

void UsersTreeModel::applyChanges(const QVector<RosterMember>& changed, const QVector<quint64>& removed) {
    if (changed.isEmpty() && removed.isEmpty()) return;
    if (!rosterKnown_) {
        // Nothing to change yet: what there is becomes the roster.
        Roster roster;
        for (const RosterMember& m : changed) if (m.userId != 0) roster.insert(m.userId, m);
        setRoster(roster);
        return;
    }

    QSet<QStandardItem*> recount;
    QSet<quint64> touched;

    for (const quint64 id : removed) {
        members_.remove(id);
        QStandardItem* item = items_.take(id);
        if (!item) continue;

        QStandardItem* group = item->parent();
        recount.insert(group);
        touched.insert(id);
        group->removeRow(item->row());
    }

    for (const RosterMember& m : changed) {
        if (m.userId == 0) continue;
        touched.insert(m.userId);

        // One the tree cannot list, as before: no row for it.
        if (m.username.isEmpty()) {
            members_.remove(m.userId);
            if (QStandardItem* item = items_.take(m.userId)) {
                recount.insert(item->parent());
                item->parent()->removeRow(item->row());
            }
            continue;
        }

        members_.insert(m.userId, m);
        QStandardItem* target = targetGroup(m);
        QStandardItem* item = items_.value(m.userId);

        if (!item) {
            item = new QStandardItem;
            item->setEditable(false);
            item->setSelectable(false);
            fill(item, m);
            target->insertRow(insertionRow(target, m), item);
            items_.insert(m.userId, item);
            recount.insert(target);
            continue;
        }

        // Moved only when its group or its place in it changed; anything else
        // is written in place, and a presence change is just that.
        QStandardItem* group = item->parent();
        const int row = item->row();
        const RosterMember* before = row > 0 ? memberOf(group->child(row - 1)) : nullptr;
        const RosterMember* after = row + 1 < group->rowCount() ? memberOf(group->child(row + 1)) : nullptr;
        const bool inPlace = group == target && (!before || listedBefore(*before, m)) && (!after || listedBefore(m, *after));

        if (inPlace) {
            fill(item, m);
            continue;
        }

        group->takeRow(row);
        fill(item, m);
        target->insertRow(insertionRow(target, m), item);
        recount.insert(group);
        recount.insert(target);
    }

    for (QStandardItem* group : std::as_const(recount))
        if (group) updateCategoryLabel(group);

    if (!touched.isEmpty()) emit membersChanged(touched);
}

void UsersTreeModel::picturesStored(const QSet<QString>& hashes) {
    if (hashes.isEmpty()) return;

    QSet<quint64> touched;
    for (auto it = items_.constBegin(); it != items_.constEnd(); ++it) {
        const auto m = members_.constFind(it.key());
        if (m == members_.constEnd() || !hashes.contains(m->avatarHash)) continue;

        const QModelIndex at = it.value()->index();
        emit dataChanged(at, at, { AvatarBase64Role });
        touched.insert(it.key());
    }

    if (!touched.isEmpty()) emit membersChanged(touched);
}

void UsersTreeModel::updateFromJson(const QJsonObject& obj) {
    Roster roster;
    for (const char* key : { "activeUsers", "inactiveUsers" }) {
        const bool connected = qstrcmp(key, "activeUsers") == 0;
        for (const QJsonValue& v : obj[QLatin1String(key)].toArray()) {
            if (!v.isObject()) continue;
            const RosterMember m = RosterMember::fromJson(v.toObject(), connected);
            if (m.userId != 0) roster.insert(m.userId, m);
        }
    }
    setRoster(roster);
}
