/**
 * @file UsersTreeModel.h
 * @brief Model behind the users tree, grouped by role.
 * @author SashexSRB
 */

#pragma once

#include <QStandardItemModel>
#include <QJsonObject>
#include <QJsonArray>
#include "src/model/Role.h"

using synapsys::model::Role;
using synapsys::model::roleFromString;

/**
 * @class UsersTreeModel
 * @brief Builds one category per role and files every user under theirs.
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
    };

    /** @brief How a user is shown in the tree. */
    enum class UserStatus {
        Online = 0,  ///< Connected.
        Offline = 1, ///< Not connected.
        Banned = 2   ///< Banned or deactivated.
    };

    /**
     * @brief Builds the model with its three empty categories.
     * @param parent Qt parent object.
     */
    explicit UsersTreeModel(QObject *parent = nullptr);

    /**
     * @brief Rebuilds the tree from a roster broadcast.
     * @param userObj The roster as it arrived.
     */
    void updateFromJson(const QJsonObject& userObj);

signals:
    /** @brief The tree was rebuilt, so views should restore their expansion state. */
    void treeRebuilt();

private:
    /** @brief The administrators category. */
    QStandardItem* adminCategory_ = nullptr;

    /** @brief The moderators category. */
    QStandardItem* modCategory_ = nullptr;

    /** @brief The members category. */
    QStandardItem* memberCategory_ = nullptr;

    /** @brief Untranslated label for the administrators category. */
    QString adminLabel_;

    /** @brief Untranslated label for the moderators category. */
    QString modLabel_;

    /** @brief Untranslated label for the members category. */
    QString memberLabel_;

    /**
     * @brief Signature of the last roster applied.
     *
     * The roster arrives often with nothing changed, so an unchanged signature
     * skips the whole rebuild, sort and relayout.
     */
    size_t lastSignature_ = 0;

    /**
     * @brief Builds one category row.
     * @param label The category's untranslated name.
     * @return The new item, owned by the model.
     */
    QStandardItem* makeCategory(const QString& label);

    /**
     * @brief The category a role belongs in.
     * @param role The role to place.
     * @return The category item.
     */
    QStandardItem* categoryFor(Role role) const;

    /**
     * @brief Rewrites a category's label with its current member count.
     * @param category The category to relabel.
     * @param baseLabel Its untranslated name.
     */
    void updateCategoryLabel(QStandardItem* category, const QString& baseLabel);

    /**
     * @brief Adds one user row under the category their role calls for.
     * @param userObj The user as the roster listed them.
     * @param status How they should be shown.
     */
    void addUserRow(const QJsonObject& userObj, UserStatus status);

    /**
     * @brief Sorts one category's users, online first and then by name.
     * @param category The category to sort.
     */
    void sortCategoryChildren(QStandardItem* category);
};
