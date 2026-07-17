#pragma once

#include <QAbstractTableModel>
#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QVector>

struct AdminUserEntry {
    qint64      userId = 0;
    QString     accountId;
    QString     username;
    QString     role;
    QDateTime   createdAt;
    bool        online = false;
    bool        banned = false; // !isActive
};

class AdminUserModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Roles {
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
};