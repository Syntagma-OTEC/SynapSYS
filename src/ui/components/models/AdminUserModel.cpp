#include "AdminUserModel.h"
#include <QJsonDocument>

QVariant AdminUserModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    switch (section) {
        case 0: return tr("label.columnUsername");
        case 1: return tr("label.columnRole");
        case 2: return tr("label.columnStatus");
        case 3: return tr("label.columnAccountId");
    }
    return {};
}

QVariant AdminUserModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= entries_.size()) return {};
    const AdminUserEntry& e = entries_.at(index.row());

    if (role == Qt::DisplayRole) {
        switch (index.column()) {
            case 0: return e.username;
            case 1: return roleToString(e.role);
            case 2: return e.banned ? tr("label.statusBanned") : (e.online ? tr("label.statusOnline") : tr("label.statusOffline"));
            case 3: return e.accountId.isEmpty() ? QStringLiteral("—") : e.accountId;
        }
    }
    if (role == UserIdRole)    return e.userId;
    if (role == AccountIdRole) return e.accountId;
    if (role == RoleFieldRole) return roleToString(e.role);
    if (role == OnlineRole)    return e.online;
    if (role == BannedRole)    return e.banned;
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