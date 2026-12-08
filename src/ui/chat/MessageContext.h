/**
 * @file MessageContext.h
 * @brief Who is who for lists of messages: names, roles, channels, the logged-in account and avatars.
 * @author SashexSRB
 */
#pragma once

#include <QColor>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QVector>

#include "src/model/NamedId.h"
#include "src/model/Role.h"
#include "src/ui/base/rows/ServerIcon.h"

class QTimer;

/** @brief The names, roles, channels, account and avatars a place's lists of messages are drawn with; shared by its lists. */
class MessageContext : public QObject {
    Q_OBJECT
public:
    MessageContext();

    /** @brief Flushes any pending avatar-cache write before going away. */
    ~MessageContext() override;

    /** @return A revision no row of any list has had. */
    static quint64 nextRevision();

    /** @brief Most usernames the avatar cache holds. */
    static constexpr int kMaxCachedAvatars = 2000;

    /** @brief Supplies the current username, and display name, for each user id; another server's person's server, for pills. */
    void setUserNames(const QHash<quint64, QString>& namesByUserId, const QHash<quint64, QString>& displayNamesByUserId = {},
                      const QHash<quint64, synapsys::ui::ServerFace>& serversByUserId = {});

    /** @return Another server's people's servers by user id, as setUserNames() gave them. */
    const QHash<quint64, synapsys::ui::ServerFace>& userServers() const { return serverByUserId_; }

    /** @brief Records which roles each user holds, from the roster, for the author colour. */
    void setUserRoles(const QHash<quint64, QVector<quint64>>& rolesByUserId);

    /** @brief Records the role list, for the author colour. */
    void setRoles(const QVector<synapsys::model::RoleDef>& roles);

    /** @brief The colour of a user's highest coloured role. @return The colour, invalid if none of their roles has one. */
    QColor authorColor(quint64 userId) const;

    /** @brief Supplies channel names, for a reply whose parent now lives in another channel. */
    void setChannelNames(const QHash<QString, QString>& namesById);

    /** @brief Records who is logged in, so a mention of them can be told apart. */
    void setOwnUserId(quint64 userId);

    /** @return The logged-in account; see setOwnUserId(). */
    quint64 ownUserId() const { return ownUserId_; }

    /** @brief Records the roles the logged-in account holds, so a mention of one of them counts. */
    void setOwnRoles(const QVector<quint64>& roles);

    /** @return The roles the logged-in account holds; see setOwnRoles(). */
    const QVector<quint64>& ownRoles() const { return ownRoles_; }

    /** @brief The name to show for an account: in a mention, a list, a notification. */
    QString nameForUserId(quint64 userId) const;

    /** @return Whether a member list has arrived, so an id missing from it is a deleted account. */
    bool rosterKnown() const { return rosterKnown_; }

    /** @return A number that changes whenever the names, roles or channels that messages' words show by id do. */
    quint64 textGeneration() const { return textGeneration_; }

    /** @return A number that changes whenever who this account is does: its id, its roles, or what the roles allow. */
    quint64 accountGeneration() const { return accountGeneration_; }

    /** @return The picture of whoever goes by @p name now, as base64; empty when there is none. */
    QString avatarForName(const QString& name) const { return profilePictureCache.value(name); }

    /** @brief The name a channel link shows. @return Its current name, or a placeholder for a channel that is gone. */
    QString nameForChannelId(quint64 channelId) const;

    /** @return Every account's current username, by id, as the roster gave them. */
    const QHash<quint64, QString>& userNames() const { return currentNameByUserId_; }

    /** @return Every display name chosen, by id; see setUserNames(). */
    const QHash<quint64, QString>& displayNames() const { return displayNameByUserId_; }

    /** @brief The username of an account, for what has to name it exactly. */
    QString usernameForUserId(quint64 userId) const { return currentNameByUserId_.value(userId); }

    /** @return Every channel's name, by id, as the tree gave them. */
    const QHash<QString, QString>& channelNames() const { return channelNames_; }

    /** @brief The name a role mention shows. @return Its current name, or a placeholder for a role that is gone. */
    QString nameForRoleId(quint64 roleId) const;

    /** @brief The colour a role mention is drawn in. @return Its colour, invalid for a role without one or one that is gone. */
    QColor colorForRoleId(quint64 roleId) const;

    /** @return Every channel's name and id, for turning typed "#name" into links. */
    synapsys::model::NamedIds channelList() const;

    /** @brief The avatar cache as it currently stands. @return Username to base64 avatar. */
    QMap<QString, QString> profilePictureCacheMap() const;

    /** @brief Where one server's avatar cache lives, under the app data directory. @return The file, or empty for a tag that is not one. */
    static QString profilePictureCachePath(const QString& serverTag);

    /** @brief Adds to the avatar cache. */
    void setProfilePictureCache(const QMap<QString, QString>& cache);

    /** @brief Which server's avatars are cached, read and saved. @p serverTag: The server's LocalVault::serverTag(), or empty. */
    void setAvatarScope(const QString& serverTag);

    /** @brief Reads the avatar cache of the server in scope from disk. */
    void loadProfilePictureCache();

    /** @brief Writes the avatar cache to disk. */
    void saveProfilePictureCache();

signals:
    /** @brief Usernames or display names changed. */
    void namesChanged();

    /** @brief Who holds which role, or the roles themselves, changed: author colours with them. */
    void colorsChanged();

    /** @brief The logged-in account or its roles changed. */
    void accountChanged();

    /** @brief Channel names changed. */
    void channelsChanged();

    /** @brief Avatars came or changed. */
    void avatarsChanged();

private:
    /** @brief Restarts the debounce timer, deferring the next cache write. */
    void scheduleProfilePictureCacheSave();

    QHash<QString, QString> profilePictureCache;   ///< Avatar per username, as base64.
    QString avatarScope_;                          ///< See setAvatarScope().
    QTimer* m_saveTimer;                           ///< Debounces disk writes, so a burst of roster updates costs one.
    QHash<quint64, QVector<quint64>> rolesByUserId_;   ///< See setUserRoles().
    QVector<synapsys::model::RoleDef> roles_;          ///< See setRoles().
    QHash<quint64, QString> currentNameByUserId_;      ///< See setUserNames().
    QHash<quint64, QString> displayNameByUserId_;      ///< See setUserNames().
    QHash<quint64, synapsys::ui::ServerFace> serverByUserId_;   ///< See setUserNames().
    bool rosterKnown_ = false;                         ///< See rosterKnown().
    QHash<QString, QString> channelNames_;             ///< See setChannelNames().
    quint64 ownUserId_ = 0;                            ///< See setOwnUserId().
    QVector<quint64> ownRoles_;                        ///< See setOwnRoles().
    quint64 textGeneration_ = 0;                       ///< See textGeneration().
    quint64 accountGeneration_ = 0;                    ///< See accountGeneration().
    mutable QHash<quint64, QColor> authorColours_;     ///< Worked out once per roster and role list; see authorColor().
};
