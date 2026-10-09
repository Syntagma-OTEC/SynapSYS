/**
 * @file AdminUserModel.h
 * @brief List model over the roster, for the Members section of the server settings.
 * @author SashexSRB
 */

#pragma once

#include <QAbstractListModel>
#include <QColor>
#include <QJsonObject>
#include <QJsonArray>
#include <QDateTime>
#include <QVector>
#include "src/model/Role.h"

/**
 * @struct AdminUserEntry
 * @brief One account as the Members section shows it.
 */
struct AdminUserEntry {
    qint64      userId = 0;      ///< The account's identifier.
    QString     accountId;       ///< Its user-facing account id; empty when redacted.
    QString     username;        ///< Its username.
    QString     displayName;     ///< The name it chose to be shown by; empty for none.
    QString     avatar;          ///< Its avatar as base64, once fetched; empty otherwise.
    QVector<quint64> roles;      ///< The roles it holds, by id.
    QDateTime   createdAt;       ///< When it was created.
    bool        online = false;  ///< Whether it is currently connected.
    bool        banned = false;  ///< Whether it is banned or deactivated.
    qint64      timedOutUntil = 0; ///< Until when it is timed out, in ms since the epoch; 0 when it is not.
};

/**
 * @class AdminUserModel
 * @brief Holds every account and exposes it as one row per member.
 */
class AdminUserModel : public QAbstractListModel {
    Q_OBJECT
public:
    /** @brief Data roles; DisplayRole is the name it is shown by. */
    enum ExtraRoles {
        UserIdRole = Qt::UserRole + 1, ///< The account's identifier.
        AccountIdRole,                 ///< Its user-facing account id.
        TopRoleNameRole,               ///< The name of its highest role, for the pill.
        OnlineRole,                    ///< Whether it is connected.
        BannedRole,                    ///< Whether it is banned.
        CreatedAtRole,                 ///< When it was created.
        AvatarRole,                    ///< Its avatar as base64, or empty.
        RankRole,                      ///< Its highest role's position, higher outranks lower.
        RoleColorRole,                 ///< Its highest coloured role's colour, invalid for none.
        RoleIdsRole,                   ///< The roles it holds, as a QVector<quint64>.
        UsernameRole,                  ///< Its username, which its picture is found by.
        TimedOutUntilRole              ///< Until when it is timed out, in ms since the epoch; 0 when it is not.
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

    /**
     * @brief Replaces the role list the rank, name and colour are read from.
     * @param roles Every role, as the server sent them.
     */
    void setRoles(const QVector<synapsys::model::RoleDef>& roles);

    /**
     * @brief The highest role among a set.
     * @param held Role ids.
     * @return The role; @everyone when none is known.
     */
    synapsys::model::RoleDef topRoleOf(const QVector<quint64>& held) const {
        return synapsys::model::topRole(roles_, held, held.contains(synapsys::model::kOwnerRoleId));
    }

    /**
     * @brief The colour of the highest coloured role among a set.
     * @param held Role ids.
     * @return The colour, invalid if none has one.
     */
    QColor colorFor(const QVector<quint64>& held) const;

private:
    /** @brief Every account, in the order the roster listed them. */
    QVector<AdminUserEntry> entries_;

    /** @brief Every role; see setRoles(). */
    QVector<synapsys::model::RoleDef> roles_;

    /** @brief Signature of the last roster applied; see UsersTreeModel. */
    size_t lastSignature_ = 0;
};
