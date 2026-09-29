#include "AdminUserModel.h"
#include <QJsonDocument>

QVariant AdminUserModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= entries_.size()) return {};
    const AdminUserEntry& e = entries_.at(index.row());

    switch (role) {
        case Qt::DisplayRole: return e.username;
        case UserIdRole:      return e.userId;
        case AccountIdRole:   return e.accountId;
        case RoleFieldRole:   return roleToString(e.role);
        case OnlineRole:      return e.online;
        case BannedRole:      return e.banned;
        case CreatedAtRole:   return e.createdAt;
        case AvatarRole:      return e.avatar;
        case RankRole:        return static_cast<int>(e.role);
    }
    return {};
}

const AdminUserEntry* AdminUserModel::entryAt(int row) const {
    return (row >= 0 && row < entries_.size()) ? &entries_.at(row) : nullptr;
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
            e.avatar    = u["profilePicture"].toString();
            e.role      = roleFromString(u["role"].toString());
            e.createdAt = QDateTime::fromString(u["createdAt"].toString(), Qt::ISODate);
            e.online    = online;
            e.banned    = !u["isActive"].toBool(true);
            entries_.push_back(e);
        }
    };

    parseArray(obj["activeUsers"].toArray(), true);
    parseArray(obj["inactiveUsers"].toArray(), false);

    endResetModel();
}