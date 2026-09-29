/**
 * @file AdminUserModel.h
 * @brief List model over the roster, for the manage-users dialog.
 * @author SashexSRB
 */

#pragma once

#include <QAbstractListModel>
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
 * @brief One account as the manage-users dialog shows it.
 */
struct AdminUserEntry {
    qint64      userId = 0;      ///< The account's identifier.
    QString     accountId;       ///< Its user-facing account id; empty when redacted.
    QString     username;        ///< Its display name.
    QString     avatar;          ///< Its avatar as base64, once fetched; empty otherwise.
    Role        role = Role::Member; ///< Its role in the hierarchy.
    QDateTime   createdAt;       ///< When it was created.
    bool        online = false;  ///< Whether it is currently connected.
    bool        banned = false;  ///< Whether it is banned or deactivated.
};

/**
 * @class AdminUserModel
 * @brief Holds every account and exposes it as one row per member.
 */
class AdminUserModel : public QAbstractListModel {
    Q_OBJECT
public:
    /** @brief Data roles; DisplayRole is the name. */
    enum ExtraRoles {
        UserIdRole = Qt::UserRole + 1, ///< The account's identifier.
        AccountIdRole,                 ///< Its user-facing account id.
        RoleFieldRole,                 ///< Its role name, lowercase.
        OnlineRole,                    ///< Whether it is connected.
        BannedRole,                    ///< Whether it is banned.
        CreatedAtRole,                 ///< When it was created.
        AvatarRole,                    ///< Its avatar as base64, or empty.
        RankRole                       ///< Its role as a number, higher outranks lower.
    };

    /**
     * @brief Builds an empty model.
     * @param parent Qt parent object.
     */
    explicit AdminUserModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    /**
     * @brief How many accounts the model holds.
     * @return The row count.
     */
    int rowCount(const QModelIndex& = {}) const override { return entries_.size(); }

    /**
     * @brief The data for one account.
     * @param index The account wanted.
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
     * @param obj The roster as it arrived, avatars resolved.
     */
    void updateFromJson(const QJsonObject& obj);
private:
    /** @brief Every account, in the order the roster listed them. */
    QVector<AdminUserEntry> entries_;

    /** @brief Signature of the last roster applied; see UsersTreeModel. */
    size_t lastSignature_ = 0;
};
