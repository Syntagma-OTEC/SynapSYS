#include "AdminUserModel.h"

#include <algorithm>

using namespace synapsys::model;

namespace {
    /** @brief Whether two entries show the same; what follows from the roles is followed by them. */
    bool sameEntry(const AdminUserEntry& a, const AdminUserEntry& b) {
        return a.userId == b.userId && a.online == b.online && a.banned == b.banned && a.timedOutUntil == b.timedOutUntil
            && a.username == b.username && a.displayName == b.displayName && a.accountId == b.accountId
            && a.avatarHash == b.avatarHash && a.roles == b.roles && a.createdAt == b.createdAt;
    }
}

QVariant AdminUserModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= entries_.size()) return {};

    const AdminUserEntry& e = entries_.at(index.row());

    switch (role) {
        case Qt::DisplayRole:  return e.displayName.isEmpty() ? e.username : e.displayName;
        case UsernameRole:     return e.username;
        case TimedOutUntilRole: return e.timedOutUntil;
        case UserIdRole:       return e.userId;
        case AccountIdRole:    return e.accountId;
        case TopRoleNameRole:  return e.topRoleName;
        case OnlineRole:       return e.online;
        case BannedRole:       return e.banned;
        case CreatedAtRole:    return e.createdAt;
        case AvatarRole:       return pictureOf(e);
        case RankRole:         return e.rank;
        case RoleColorRole:    return e.colour;
        case RoleIdsRole:      return QVariant::fromValue(e.roles);
    }
    return {};
}

const AdminUserEntry* AdminUserModel::entryAt(int row) const {
    return (row >= 0 && row < entries_.size()) ? &entries_.at(row) : nullptr;
}

QColor AdminUserModel::colorFor(const QVector<quint64>& held) const {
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

void AdminUserModel::decorate(AdminUserEntry& e) const {
    // Read on every compare and paint, so worked out once here instead.
    const bool owner = e.roles.contains(kOwnerRoleId);
    e.rank = topPosition(roles_, e.roles, owner);
    e.topRoleName = topRole(roles_, e.roles, owner).name;
    e.colour = colorFor(e.roles);
}

AdminUserEntry AdminUserModel::entryFrom(const RosterMember& m) const {
    AdminUserEntry e;
    e.userId        = static_cast<qint64>(m.userId);
    e.accountId     = m.accountId; // absent (redacted) → empty
    e.username      = m.username;
    e.displayName   = m.displayName;
    e.avatarHash    = m.avatarHash;
    e.roles         = m.roles;
    e.createdAt     = m.createdAt;
    e.online        = m.connected;
    e.banned        = !m.active;
    e.timedOutUntil = m.timedOutUntil;
    decorate(e);
    return e;
}

void AdminUserModel::reindex() {
    rowById_.clear();
    rowById_.reserve(entries_.size());
    for (int row = 0; row < entries_.size(); ++row) rowById_.insert(entries_.at(row).userId, row);
}

void AdminUserModel::setRoles(const QVector<RoleDef>& roles) {
    // Names, ranks and colours all come from the list, so every row changes.
    beginResetModel();
    roles_ = roles;
    for (AdminUserEntry& e : entries_) decorate(e);
    endResetModel();
}

void AdminUserModel::setRoster(const Roster& roster) {
    if (!rosterKnown_) {
        rosterKnown_ = true;
        beginResetModel();
        entries_.clear();
        entries_.reserve(roster.size());
        for (const RosterMember& m : roster) entries_.append(entryFrom(m));
        reindex();
        endResetModel();
        return;
    }

    // A fresh roster on a reconnect mostly repeats what is shown.
    QVector<RosterMember> changed;
    for (const RosterMember& m : roster) changed.append(m);
    QVector<quint64> removed;
    for (const AdminUserEntry& e : std::as_const(entries_))
        if (!roster.contains(static_cast<quint64>(e.userId))) removed.append(static_cast<quint64>(e.userId));
    applyChanges(changed, removed);
}

void AdminUserModel::applyChanges(const QVector<RosterMember>& changed, const QVector<quint64>& removed) {
    if (changed.isEmpty() && removed.isEmpty()) return;
    if (!rosterKnown_) {
        Roster roster;
        for (const RosterMember& m : changed) if (m.userId != 0) roster.insert(m.userId, m);
        setRoster(roster);
        return;
    }

    // Gone first, from the bottom up so the rows above keep their numbers.
    QVector<int> gone;
    for (const quint64 id : removed)
        if (const auto it = rowById_.constFind(static_cast<qint64>(id)); it != rowById_.constEnd()) gone.append(*it);
    std::sort(gone.begin(), gone.end(), std::greater<int>());
    gone.erase(std::unique(gone.begin(), gone.end()), gone.end());
    for (const int row : std::as_const(gone)) {
        beginRemoveRows({}, row, row);
        entries_.remove(row);
        endRemoveRows();
    }
    if (!gone.isEmpty()) reindex();

    for (const RosterMember& m : changed) {
        if (m.userId == 0) continue;
        AdminUserEntry e = entryFrom(m);

        const auto it = rowById_.constFind(e.userId);
        if (it == rowById_.constEnd()) {
            const int row = entries_.size();
            beginInsertRows({}, row, row);
            entries_.append(std::move(e));
            rowById_.insert(entries_.last().userId, row);
            endInsertRows();
            continue;
        }

        // In place: the members list re-sorts that one row, not the rest.
        const int row = *it;
        if (sameEntry(entries_.at(row), e)) continue;
        entries_[row] = std::move(e);
        emit dataChanged(index(row), index(row));
    }
}

void AdminUserModel::picturesStored(const QSet<QString>& hashes) {
    if (hashes.isEmpty()) return;
    for (int row = 0; row < entries_.size(); ++row)
        if (hashes.contains(entries_.at(row).avatarHash)) emit dataChanged(index(row), index(row), { AvatarRole });
}

void AdminUserModel::updateFromJson(const QJsonObject& obj) {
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
