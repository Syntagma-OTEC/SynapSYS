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
#include <QHash>
#include <QSet>
#include <functional>
#include "src/model/Role.h"
#include "src/model/RosterMember.h"

/**
 * @struct AdminUserEntry
 * @brief One account as the Members section shows it.
 */
struct AdminUserEntry {
    qint64      userId = 0;      ///< The account's identifier.
    QString     accountId;       ///< Its user-facing account id; empty when redacted.
    QString     username;        ///< Its username.
    QString     displayName;     ///< The name it chose to be shown by; empty for none.
    QString     avatarHash;      ///< The hash naming its avatar; the image is read from the store when drawn.
    QVector<quint64> roles;      ///< The roles it holds, by id.
    int         rank = 0;        ///< Its highest role's position, worked out once per change.
    QString     topRoleName;     ///< Its highest role's name, likewise.
    QColor      colour;          ///< Its highest coloured role's colour, likewise; invalid for none.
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
     * @brief The entry of one member.
     * @param userId The member.
     * @return A pointer to the entry, or null for someone not in the roster.
     */
    const AdminUserEntry* entryFor(qint64 userId) const {
        const auto it = rowById_.constFind(userId);
        return it == rowById_.constEnd() ? nullptr : &entries_.at(*it);
    }

    /**
     * @brief The row of one member.
     * @param userId The member.
     * @return The row, or an invalid index for someone not in the roster.
     */
    QModelIndex indexOf(qint64 userId) const {
        const auto it = rowById_.constFind(userId);
        return it == rowById_.constEnd() ? QModelIndex() : index(*it);
    }

    /**
     * @brief A member's avatar, read from the store by its hash.
     * @param e The member.
     * @return The base64 image, or empty.
     */
    QString pictureOf(const AdminUserEntry& e) const {
        return e.avatarHash.isEmpty() || !pictureSource_ ? QString() : pictureSource_(e.avatarHash);
    }

    /**
     * @brief Where an avatar is read from, by its hash, when one is asked for.
     * @param source Returns the base64 image held under a hash, or empty.
     */
    void setPictureSource(std::function<QString(const QString&)> source) { pictureSource_ = std::move(source); }

    /**
     * @brief Takes a whole roster; once one is held, only the rows that differ change.
     * @param roster Every member, by user id.
     */
    void setRoster(const synapsys::model::Roster& roster);

    /**
     * @brief Applies what changed in the roster, row by row.
     * @param changed Members new to the roster or listed differently than before.
     * @param removed Members who left it.
     */
    void applyChanges(const QVector<synapsys::model::RosterMember>& changed, const QVector<quint64>& removed);

    /**
     * @brief Pictures have arrived: the rows showing them are drawn again.
     * @param hashes The hashes now held.
     */
    void picturesStored(const QSet<QString>& hashes);

    /**
     * @brief Takes a roster as the server lists it; see setRoster().
     * @param obj The roster, "activeUsers" and "inactiveUsers".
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
    /** @brief Every account, in the order they joined the roster. */
    QVector<AdminUserEntry> entries_;

    /** @brief Each account's row, by user id. */
    QHash<qint64, int> rowById_;

    /** @brief Whether a roster has been applied since the model was made. */
    bool rosterKnown_ = false;

    /** @brief Every role; see setRoles(). */
    QVector<synapsys::model::RoleDef> roles_;

    /** @brief See setPictureSource(). */
    std::function<QString(const QString&)> pictureSource_;

    /**
     * @brief An entry for a member, its rank, top role and colour worked out.
     * @param m The member.
     * @return The entry.
     */
    AdminUserEntry entryFrom(const synapsys::model::RosterMember& m) const;

    /**
     * @brief Works out what an entry's roles mean under the current role list.
     * @param e The entry; written in place.
     */
    void decorate(AdminUserEntry& e) const;

    /** @brief Rebuilds rowById_ from entries_. */
    void reindex();
};
