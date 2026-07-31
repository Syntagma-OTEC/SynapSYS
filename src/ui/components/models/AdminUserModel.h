#pragma once

#include <QAbstractTableModel>
#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QVector>
#include "../../model/Role.h"

using synapsys::model::Role;
using synapsys::model::roleFromString;
using synapsys::model::roleToString;

struct AdminUserEntry {
    qint64      userId = 0;
    QString     accountId;
    QString     username;
    Role        role = Role::Member;
    QDateTime   createdAt;
    bool        online = false;
    bool        banned = false; // !isActive
};

class AdminUserModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum ExtraRoles {
        UserIdRole = Qt::UserRole + 1,
        AccountIdRole,
        RoleFieldRole,
        OnlineRole,
        BannedRole
    };

    explicit AdminUserModel(QObject *parent = nullptr) : QAbstractTableModel(parent) {}

    int rowCount(const QModelIndex& = {}) const override { return entries_.size(); }
    int columnCount(const QModelIndex& = {}) const override { return 4; }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    QVariant data(const QModelIndex& index, int role) const override;

    const AdminUserEntry* entryAt(int row) const;

    void updateFromJson(const QJsonObject& obj);
private:
    QVector<AdminUserEntry> entries_;

    // See UsersTreeModel::lastSignature_. Same purpose here.
    size_t lastSignature_ = 0;
};