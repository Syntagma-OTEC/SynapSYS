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

#include "src/ui/components/delegates/PresenceAvatar.h"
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
        UsernameRole = Qt::UserRole + 1, ///< The user's username: what they are known by, never shown in their place.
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
        DisplayNameRole,                 ///< The name they chose to be shown by, empty for none.
        ShownNameRole,                   ///< What they are shown as: their display name, or their username without one.
        GroupNameRole,                   ///< On a group's row: its name, without the count its heading carries.
        TimedOutUntilRole,               ///< Until when they are timed out, in ms since the epoch; 0 when they are not.
    };

    /** @brief How a user is shown in the tree. */
    enum class UserStatus {
        Online = 0,       ///< Connected.
        Offline = 1,      ///< Not connected, or not showing it.
        Banned = 2,       ///< Banned or deactivated.
        Idle = 3,         ///< Connected, and away.
        DoNotDisturb = 4  ///< Connected, with notifications held.
    };

    /**
     * @brief Whether a status is someone connected: Online, Idle or Do Not Disturb.
     * @param status The status.
     * @return true for the three listed with those online.
     */
    static bool isPresent(UserStatus status) {
        return status == UserStatus::Online || status == UserStatus::Idle || status == UserStatus::DoNotDisturb;
    }

    /**
     * @brief The mark a status puts in the corner of a picture.
     * @param status The status.
     * @return The mark; none for someone offline, whose row fades instead.
     */
    static PresenceAvatar::Mark markFor(UserStatus status) {
        switch (status) {
            case UserStatus::Online:       return PresenceAvatar::Mark::Online;
            case UserStatus::Idle:         return PresenceAvatar::Mark::Idle;
            case UserStatus::DoNotDisturb: return PresenceAvatar::Mark::DoNotDisturb;
            case UserStatus::Banned:       return PresenceAvatar::Mark::Banned;
            case UserStatus::Offline:      break;
        }
        return PresenceAvatar::Mark::None;
    }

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

    /**
     * @brief Finds a member's row.
     * @param userId The member.
     * @return Their row, or an invalid index for someone not in the roster.
     */
    QModelIndex indexOfUser(quint64 userId) const;

    /**
     * @brief What a member is shown as.
     * @param userId The member.
     * @return Their display name, else their username; empty for someone not in the roster.
     */
    QString shownNameOf(quint64 userId) const {
        const QModelIndex row = indexOfUser(userId);
        return row.isValid() ? row.data(ShownNameRole).toString() : QString();
    }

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
