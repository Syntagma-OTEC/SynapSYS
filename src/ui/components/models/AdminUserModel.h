/**
 * @file AdminUserModel.h
 * @brief Table model over the roster, for the manage-users dialog.
 * @author SashexSRB
 */

#pragma once

#include <QAbstractTableModel>
#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QVector>
#include "src/model/Role.h"

using synapsys::model::Role;
using synapsys::model::roleFromString;
using synapsys::model::roleToString;

/**
 * @struct AdminUserEntry
 * @brief One account as the manage-users table shows it.
 */
struct AdminUserEntry {
    qint64      userId = 0;      ///< The account's identifier.
    QString     accountId;       ///< Its user-facing account id.
    QString     username;        ///< Its display name.
    Role        role = Role::Member; ///< Its role in the hierarchy.
    QDateTime   createdAt;       ///< When it was created.
    bool        online = false;  ///< Whether it is currently connected.
    bool        banned = false;  ///< Whether it is banned or deactivated.
};

/**
 * @class AdminUserModel
 * @brief Holds every account and exposes it as rows for the admin table.
 */
class AdminUserModel : public QAbstractTableModel {
    Q_OBJECT
public:
    /** @brief Data roles beyond the displayed columns. */
    enum ExtraRoles {
        UserIdRole = Qt::UserRole + 1, ///< The account's identifier.
        AccountIdRole,                 ///< Its user-facing account id.
        RoleFieldRole,                 ///< Its role name, lowercase.
        OnlineRole,                    ///< Whether it is connected.
        BannedRole                     ///< Whether it is banned.
    };

    /**
     * @brief Builds an empty model.
     * @param parent Qt parent object.
     */
    explicit AdminUserModel(QObject *parent = nullptr) : QAbstractTableModel(parent) {}

    /**
     * @brief How many accounts the model holds.
     * @return The row count.
     */
    int rowCount(const QModelIndex& = {}) const override { return entries_.size(); }

    /**
     * @brief How many columns the table shows.
     * @return Always four: name, account id, role and status.
     */
    int columnCount(const QModelIndex& = {}) const override { return 4; }

    /**
     * @brief The text for one column header.
     * @param section Which column or row.
     * @param orientation Which header is being asked for.
     * @param role The data role wanted.
     * @return The header text, or an invalid variant.
     */
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    /**
     * @brief The data for one cell.
     * @param index The cell wanted.
     * @param role The data role wanted.
     * @return The value, or an invalid variant.
     */
    QVariant data(const QModelIndex& index, int role) const override;

    /**
     * @brief The entry behind one row.
     * @param row The row wanted.
     * @return A pointer to the entry, or null if the row is out of range.
     */
    const AdminUserEntry* entryAt(int row) const;

    /**
     * @brief Rebuilds the model from a roster broadcast.
     * @param obj The roster as it arrived.
     */
    void updateFromJson(const QJsonObject& obj);
private:
    /** @brief Every account, in the order the roster listed them. */
    QVector<AdminUserEntry> entries_;

    /** @brief Signature of the last roster applied; see UsersTreeModel. */
    size_t lastSignature_ = 0;
};
