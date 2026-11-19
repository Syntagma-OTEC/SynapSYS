/**
 * @file UsersTreeModel.h
 * @brief Model behind the users tree, grouped by hoisted role.
 * @author SashexSRB
 *
 * How a server's members are listed: those who are connected are grouped by
 * the highest role that asks to be shown separately, highest role first,
 * with everyone else connected under Online; everyone not connected goes
 * under Offline at the end, whatever roles they hold.
 *
 * Kept up to date member by member: a change of presence or profile touches
 * that member's row, and moves it if its group or place changed. The tree is
 * built whole only for the first roster and when the roles change.
 */

#pragma once

#include "src/ui/components/delegates/PresenceAvatar.h"
#include <QColor>
#include <QStandardItemModel>
#include <QJsonObject>
#include <QJsonArray>
#include <QSet>
#include <functional>
#include "src/model/Role.h"
#include "src/model/RosterMember.h"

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
        AvatarBase64Role,                ///< Their avatar, once it has been fetched; read from the picture store when asked for.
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
        DetailRole,                      ///< What a place says of them, under the name while they set no status line.
        ServerNameRole,                  ///< On a group's row: the server it lists, on its badge; empty for a role's group.
        ServerKeyRole,                   ///< On a group's row: that server's key, for its badge.
        ServerIconRole,                  ///< On a group's row: that server's icon, for its badge.
        PeerServerRole,                  ///< Their server's fingerprint; empty for this server.
        PeerUserRole,                    ///< Their user id on their server, as text.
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
     * @brief Takes a whole roster: built once, then only what differs is touched.
     * @param roster Every member, by user id.
     */
    void setRoster(const synapsys::model::Roster& roster);

    /** @brief Names the Online and Offline groups again in the language now in use. */
    void retranslate();

    /**
     * @brief Applies what changed in the roster.
     * @param changed Members new to the roster or listed differently than before.
     * @param removed Members who left it.
     */
    void applyChanges(const QVector<synapsys::model::RosterMember>& changed, const QVector<quint64>& removed);

    /**
     * @brief Pictures the roster names have arrived: the rows showing them are drawn again.
     * @param hashes The hashes now held.
     */
    void picturesStored(const QSet<QString>& hashes);

    /**
     * @brief Where a member's picture is read from, by its hash, when one is asked for.
     * @param source Returns the base64 image held under a hash, or empty.
     */
    void setPictureSource(std::function<QString(const QString&)> source) { pictureSource_ = std::move(source); }

    /**
     * @brief Takes a roster as the server lists it; see setRoster().
     * @param userObj The roster, "activeUsers" and "inactiveUsers".
     */
    void updateFromJson(const QJsonObject& userObj);

    /**
     * @brief The data of a row; a picture is read from the store, by its hash, only when asked for.
     * @param index The row.
     * @param role The data role.
     * @return The value.
     */
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

    /**
     * @brief Everyone in the roster, as last applied.
     * @return The members, by user id.
     */
    const synapsys::model::Roster& members() const { return members_; }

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
        const auto it = members_.constFind(userId);
        return it == members_.constEnd() ? QString() : it->shownName();
    }

    /**
     * @brief A member's username.
     * @param userId The member.
     * @return Their username; empty for someone not in the roster.
     */
    QString usernameOf(quint64 userId) const { return members_.value(userId).username; }

    /**
     * @brief A member's picture.
     * @param userId The member.
     * @return Their avatar, base64; empty for none or someone not in the roster.
     */
    QString avatarOf(quint64 userId) const {
        const QString hash = members_.value(userId).avatarHash;
        return hash.isEmpty() || !pictureSource_ ? QString() : pictureSource_(hash);
    }

    /**
     * @brief How a member is shown.
     * @param m The member.
     * @return Their status in the tree.
     */
    static UserStatus statusOf(const synapsys::model::RosterMember& m);

signals:
    /** @brief The tree was rebuilt, so views should restore their expansion state. */
    void treeRebuilt();

    /**
     * @brief Members changed, joined or left without the tree being rebuilt.
     * @param userIds Who.
     */
    void membersChanged(const QSet<quint64>& userIds);

private:
    /** @brief Every role, highest first; see setRoles(). */
    QVector<synapsys::model::RoleDef> roles_;

    /** @brief Everyone in the roster, by user id; see setRoster(). */
    synapsys::model::Roster members_;

    /** @brief Whether a roster has been applied since the model was made. */
    bool rosterKnown_ = false;

    /** @brief Each member's row, by user id. */
    QHash<quint64, QStandardItem*> items_;

    /** @brief The group each hoisted role fills, by role id; kEveryoneRoleId for the Online group. */
    QHash<quint64, QStandardItem*> groups_;

    /** @brief Each hoisted role's position, by id: the highest a member holds picks their group. */
    QHash<quint64, int> hoistPosition_;

    /** @brief Everyone not connected, banned accounts included; owned by the model. */
    QStandardItem* offline_ = nullptr;

    /** @brief See setPictureSource(). */
    std::function<QString(const QString&)> pictureSource_;

    /**
     * @brief Builds one category row.
     * @param label The category's name.
     * @return The new item, owned by the model.
     */
    QStandardItem* makeCategory(const QString& label);

    /** @brief Rebuilds the groups from roles_, then files every member of members_. */
    void rebuild();

    /**
     * @brief The group a connected user belongs in: their highest hoisted role's, or Online.
     * @param held The roles they hold.
     * @return The group item.
     */
    QStandardItem* groupFor(const QVector<quint64>& held) const;

    /**
     * @brief The group a member is listed under.
     * @param m The member.
     * @return Their role's group or Online when connected, Offline otherwise.
     */
    QStandardItem* targetGroup(const synapsys::model::RosterMember& m) const;

    /**
     * @brief Rewrites a category's label with its current member count.
     * @param category The category to relabel.
     */
    void updateCategoryLabel(QStandardItem* category);

    /**
     * @brief Writes a member into their row; on a row in the tree, only what differs.
     * @param item The row.
     * @param m The member.
     */
    void fill(QStandardItem* item, const synapsys::model::RosterMember& m);

    /**
     * @brief Where a member goes among a group's rows: connected before banned, then by name.
     * @param group The group, without the member in it.
     * @param m The member.
     * @return The row to insert at.
     */
    int insertionRow(const QStandardItem* group, const synapsys::model::RosterMember& m) const;

    /**
     * @brief Whether one member is listed before another.
     * @param a The one.
     * @param b The other.
     * @return true if @p a comes first.
     */
    static bool listedBefore(const synapsys::model::RosterMember& a, const synapsys::model::RosterMember& b);

    /**
     * @brief The member behind a row of the tree.
     * @param item The row.
     * @return The member, or null for a row that is not one.
     */
    const synapsys::model::RosterMember* memberOf(const QStandardItem* item) const;
};
