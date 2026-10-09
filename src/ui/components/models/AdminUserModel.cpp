#include "AdminUserModel.h"
#include <QJsonDocument>

using namespace synapsys::model;

QVariant AdminUserModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= entries_.size()) return {};

    const AdminUserEntry& e = entries_.at(index.row());

    switch (role) {
        case Qt::DisplayRole:  return e.displayName.isEmpty() ? e.username : e.displayName;
        case UsernameRole:     return e.username;
        case TimedOutUntilRole: return e.timedOutUntil;
        case UserIdRole:       return e.userId;
        case AccountIdRole:    return e.accountId;
        case TopRoleNameRole:  return topRoleOf(e.roles).name;
        case OnlineRole:       return e.online;
        case BannedRole:       return e.banned;
        case CreatedAtRole:    return e.createdAt;
        case AvatarRole:       return e.avatar;
        case RankRole:         return topPosition(roles_, e.roles, e.roles.contains(kOwnerRoleId));
        case RoleColorRole:    return colorFor(e.roles);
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

void AdminUserModel::setRoles(const QVector<RoleDef>& roles) {
    // Names, ranks and colours all come from the list, so every row changes.
    beginResetModel();
    roles_ = roles;
    endResetModel();
}

void AdminUserModel::updateFromJson(const QJsonObject& obj) {
    const QByteArray raw = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    const size_t signature = qHash(raw);
    if (signature == lastSignature_) return; // roster unchanged since last update
    lastSignature_ = signature;

    beginResetModel();
    entries_.clear();

    auto parseArray = [&](const QJsonArray& arr, bool online) {
        for (const auto& v : arr) {
            if (!v.isObject()) continue;

            QJsonObject u = v.toObject();
            AdminUserEntry e;
            e.userId    = u["userId"].toString().toLongLong();
            e.accountId = u["accountId"].toString(); // absent (redacted) → empty
            e.username  = u["username"].toString();
            e.displayName = u["displayName"].toString();
            e.avatar    = u["profilePicture"].toString();

            for (const QJsonValue& r : u["roles"].toArray()) {
                const quint64 id = r.toString().toULongLong();
                if (id != 0) e.roles.append(id);
            }

            e.createdAt = QDateTime::fromString(u["createdAt"].toString(), Qt::ISODate);
            e.online    = online;
            e.banned    = !u["isActive"].toBool(true);
            e.timedOutUntil = u["timedOutUntil"].toString().toLongLong();
            entries_.push_back(e);
        }
    };

    parseArray(obj["activeUsers"].toArray(), true);
    parseArray(obj["inactiveUsers"].toArray(), false);

    endResetModel();
}
