/**
 * @file UiMessageModel.h
 * @brief Model for storing and managing chat messages, including profile pictures.
 * @author SashexSRB
 */

#pragma once

#include <QAbstractListModel>
#include <QFile>
#include <QDir>
#include <QTimer>
#include "src/model/Message.h"

using synapsys::model::Message;

/**
 * @class UiMessageModel
 * @brief Holds the messages on screen and the avatars they are painted with.
 */
class UiMessageModel : public QAbstractListModel {
    Q_OBJECT

public:
    /**
     * @brief Constructs the message model.
     * @param parent Optional parent QObject.
     */
    explicit UiMessageModel(QObject *parent = nullptr);

    /** @brief Flushes any pending avatar-cache write before going away. */
    ~UiMessageModel() override;

    /**
     * @enum Roles
     * @brief Roles for accessing message data.
     */
    enum Roles {
        UsernameRole = Qt::UserRole + 1,    ///< Display name of the sender.
        ContentRole,                        ///< The message text.
        TimestampRole,                      ///< When it was sent, formatted.
        ProfilePictureRole,                 ///< The sender's avatar as base64.
        MessageIdRole,                      ///< The message's snowflake id.
        EditedRole,                         ///< Whether it has been edited.
        DeletedRole,                        ///< Whether it is a tombstone.
        AuthorRoleRole                      ///< The sender's role name.
    };

    /**
     * @brief How many messages the model holds.
     * @param parent Unused; the model is flat.
     * @return The row count.
     */
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;

    /**
     * @brief The avatar cache as it currently stands.
     * @return Username to base64 avatar.
     */
    QMap<QString, QString> profilePictureCacheMap() const;

    /**
     * @brief Replaces the avatar cache.
     * @param cache Username to base64 avatar.
     */
    void setProfilePictureCache(const QMap<QString, QString>& cache);


    /**
     * @brief Supplies the current display name for each user id.
     *
     * Messages store the name their author had when they sent them, so
     * resolving through the user id is what makes a rename update the whole
     * loaded history at once, avatars included.
     *
     * @param namesByUserId Current display name per user id.
     */
    void setUserNames(const QHash<quint64, QString>& namesByUserId);

    /**
     * @brief The data for one message and role.
     * @param index The message wanted.
     * @param role The data role wanted.
     * @return The value, or an invalid variant.
     */
    QVariant data(const QModelIndex &index, int role) const override;

    /**
     * @brief Appends one message.
     * @param msg The message to add.
     */
    void addMessage(const Message &msg);

    /**
     * @brief Replaces the whole message list in one operation.
     *
     * Used for history loads, where inserting row by row is far slower.
     *
     * @param messages The messages to show, oldest first.
     */
    void setMessages(const QList<Message>& messages);

    /** @brief Removes every message from the model. */
    void clear();

    /** @brief Reads the avatar cache from disk. */
    void loadProfilePictureCache();

    /** @brief Writes the avatar cache to disk. */
    void saveProfilePictureCache();

    /** @brief Tells the views to repaint with the current avatars. */
    void refreshProfilePictures();

    /**
     * @brief Prepends an older page of history.
     * @param messages The messages to add, oldest first.
     */
    void prependMessages(const QList<Message>& messages);

    /**
     * @brief Rewrites one message's text and marks it edited.
     * @param messageId The message to change.
     * @param newContent Its new text.
     */
    void editMessage(const QString& messageId, const QString& newContent);

    /**
     * @brief Tombstones a message, or removes it outright.
     * @param messageId The message to delete.
     * @param hard true to remove the row, false to leave a tombstone.
     */
    void deleteMessage(const QString& messageId, bool hard);

    /**
     * @brief The oldest message currently loaded, for pagination.
     * @return Its id, empty if the model has no messages.
     */
    QString oldestMessageId() const;


private:
    /** @brief The messages on screen, oldest first. */
    QList<Message> m_messages;

    /** @brief Avatar per username, as base64. */
    QHash<QString, QString> profilePictureCache;

    /** @brief Current display name per user id; see setUserNames(). */
    QHash<quint64, QString> currentNameByUserId_;

    /**
     * @brief The name to show for one message.
     * @param msg The message to name the author of.
     * @return The author's current name, or the stored one if it is unknown.
     */
    QString displayNameFor(const Message& msg) const;

    /** @brief Debounces disk writes, so a burst of roster updates costs one. */
    QTimer* m_saveTimer;

    /** @brief Restarts the debounce timer, deferring the next cache write. */
    void scheduleProfilePictureCacheSave();
};
