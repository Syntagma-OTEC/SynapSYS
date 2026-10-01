/**
 * @file UsersTreeModel.h
 * @brief Model behind the users tree, grouped by hoisted role.
 * @author SashexSRB
 *
 * How a server's members are listed: those who are connected are grouped by
 * the highest role that asks to be shown separately, highest role first,
 * with everyone else connected under Online; everyone not connected goes
 * under Offline at the end, whatever roles they hold.
 */

#pragma once

#include <QColor>
#include <QStandardItemModel>
#include <QJsonObject>
#include <QJsonArray>
#include "src/model/Role.h"

/**
 * @class UsersTreeModel
 * @brief Files every connected user under their highest hoisted role, and the rest under Offline.
 */
class UsersTreeModel : public QStandardItemModel {
    Q_OBJECT
public:
    /** @brief Data roles carried by each user row. */
    enum UserDataRoles {
        UsernameRole = Qt::UserRole + 1, ///< The user's display name.
        AvatarBase64Role,                ///< Their avatar, once it has been fetched.
        AvatarHashRole,                  ///< The content hash naming that avatar.
        StatusRole,                      ///< Their presence, as a UserStatus.
        UserIdRole,                      ///< Their user id.
        MailboxEnabledRole,              ///< Whether they accept offline messages.
        RoleColorRole,                   ///< Their highest coloured role's colour, invalid for none.
        RoleIdsRole,                     ///< The roles they hold, as a QVector<quint64>.
        BioRole,                         ///< Their bio, for the member card.
        BannerHashRole,                  ///< The hash naming their banner, empty for none.
        CreatedAtRole,                   ///< When they joined, as a QDateTime.
        CustomStatusRole,                ///< The line they chose to show under their name, empty for none.
    };

    /** @brief How a user is shown in the tree. */
    enum class UserStatus {
        Online = 0,  ///< Connected.
        Offline = 1, ///< Not connected.
        Banned = 2   ///< Banned or deactivated.
    };

    /**
     * @brief Builds the model with only the members group.
     * @param parent Qt parent object.
     */
    explicit UsersTreeModel(QObject *parent = nullptr);

    /**
     * @brief Replaces the role list the groups are built from and rebuilds.
     * @param roles Every role, as the server sent them.
     */
    void setRoles(const QVector<synapsys::model::RoleDef>& roles);

    /**
     * @brief Rebuilds the tree from a roster broadcast.
     * @param userObj The roster as it arrived.
     */
    void updateFromJson(const QJsonObject& userObj);

    /**
     * @brief The colour of a user's highest coloured role.
     * @param held The roles they hold.
     * @return The colour, invalid if none has one.
     */
    QColor colorFor(const QVector<quint64>& held) const;

signals:
    /** @brief The tree was rebuilt, so views should restore their expansion state. */
    void treeRebuilt();

private:
    /** @brief Every role, highest first; see setRoles(). */
    QVector<synapsys::model::RoleDef> roles_;

    /** @brief The last roster applied, kept to rebuild when the roles change. */
    QJsonObject lastRoster_;

    /** @brief The group each hoisted role fills, by role id; kEveryoneRoleId for the Online group. */
    QHash<quint64, QStandardItem*> groups_;

    /** @brief Everyone not connected, banned accounts included; owned by the model. */
    QStandardItem* offline_ = nullptr;

    /**
     * @brief Signature of the last roster and role list applied.
     *
     * The roster arrives often with nothing changed, so an unchanged signature
     * skips the whole rebuild, sort and relayout.
     */
    size_t lastSignature_ = 0;

    /**
     * @brief Builds one category row.
     * @param label The category's name.
     * @return The new item, owned by the model.
     */
    QStandardItem* makeCategory(const QString& label);

    /** @brief Rebuilds the groups from roles_, then refiles lastRoster_. */
    void rebuild();

    /**
     * @brief The group a connected user belongs in: their highest hoisted role's, or Online.
     * @param held The roles they hold.
     * @return The group item.
     */
    QStandardItem* groupFor(const QVector<quint64>& held) const;

    /**
     * @brief Rewrites a category's label with its current member count.
     * @param category The category to relabel.
     * @param baseLabel Its name.
     */
    void updateCategoryLabel(QStandardItem* category, const QString& baseLabel);

    /**
     * @brief Adds one user row under the group their presence and roles call for.
     * @param userObj The user as the roster listed them.
     * @param status How they should be shown.
     */
    void addUserRow(const QJsonObject& userObj, UserStatus status);

    /**
     * @brief Sorts one category's users: connected before banned, then by name.
     * @param category The category to sort.
     */
    void sortCategoryChildren(QStandardItem* category);
};
