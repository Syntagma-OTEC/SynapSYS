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
 * @brief QAbstractListModel subclass representing a list of chat messages.
 *
 * Provides roles for username, message content, timestamp, and profile picture,
 * and manages a cache of profile pictures.
 */
class UiMessageModel : public QAbstractListModel {
    Q_OBJECT

public:
    /**
     * @brief Constructs the message model.
     * @param parent Optional parent QObject.
     */
    explicit UiMessageModel(QObject *parent = nullptr);
    ~UiMessageModel() override;

    /**
     * @enum Roles
     * @brief Roles for accessing message data.
     */
    enum Roles {
        UsernameRole = Qt::UserRole + 1,    ///< Username of the message sender
        ContentRole,                        ///< Text content of the message
        TimestampRole,                      ///< Timestamp string of the message
        ProfilePictureRole,                 ///< Base64 or path of sender's profile picture
        MessageIdRole,                      ///< Snowflake ID of the message
        EditedRole,                         ///< bool whether message was edited
        DeletedRole,                        ///< bool whether message was soft-deleted
        AuthorRoleRole                      ///< role string
    };

    /**
     * @brief Returns the number of messages in the model.
     * @param parent Unused.
     * @return Number of rows (messages) in the model.
     */
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;

    /**
     * @brief Retrieves the current profile picture cache.
     * @return Map from username to cached profile picture string.
     */
    QMap<QString, QString> profilePictureCacheMap() const;

    /**
     * @brief Updates the profile picture cache.
     * @param cache Map from username to profile picture string to update.
     */
    void setProfilePictureCache(const QMap<QString, QString>& cache);


    /**
     * @brief Supplies the current display name for each user id.
     *
     * Messages store the name their author had when they sent them, so without
     * this a rename leaves every message already on screen showing the old name
     * and - because the avatar is looked up by name - the old picture too.
     * Resolving through the user id instead means a rename updates the whole
     * loaded history at once.
     */
    void setUserNames(const QHash<quint64, QString>& namesByUserId);
    /**
     * @brief Returns message data for a given role.
     * @param index Model index of the message.
     * @param role Role for which data is requested.
     * @return QVariant containing the requested data, or invalid if index/role invalid.
     */
    QVariant data(const QModelIndex &index, int role) const override;

    /**
     * @brief Adds a new message to the model.
     * @param msg Message to append.
     */
    void addMessage(const Message &msg);

    /**
     * @brief Replaces the whole message list in one operation.
     *
     * Used for bulk history loads instead of clear() + addMessage() in a
     * loop, which does one beginInsertRows/endInsertRows per message and
     * gets very slow for a channel with real history depth.
     */
    void setMessages(const QList<Message>& messages);

    /**
     * @brief Clears all messages from the model.
     */
    void clear();

    /**
     * @brief Loads the profile picture cache from file.
     */
    void loadProfilePictureCache();

    /**
     * @brief Saves the current profile picture cache to file.
     */
    void saveProfilePictureCache();

    /**
     * @brief Refreshes all views to show updated profile pictures.
     */
    void refreshProfilePictures();

    /** @brief Prepends older messages (pagination — scroll up). */
    void prependMessages(const QList<Message>& messages);

    /** @brief Updates message content and marks as edited. */
    void editMessage(const QString& messageId, const QString& newContent);

    /** @brief Marks message as deleted (soft) or removes it (hard). */
    void deleteMessage(const QString& messageId, bool hard);

    /** @brief Returns the ID of the oldest visible message for pagination. */
    QString oldestMessageId() const;


private:
    /** @brief List of chat messages. */
    QList<Message> m_messages;

    /** @brief Cache for username -> profile picture. QHash: lookup order never matters here. */
    QHash<QString, QString> profilePictureCache;

    /** @brief Current display name per user id; see setUserNames(). */
    QHash<quint64, QString> currentNameByUserId_;

    /**
     * @brief The name to show for @p msg - current if we know it, stored otherwise.
     */
    QString displayNameFor(const Message& msg) const;

    /** @brief Debounces disk writes so a burst of user-list updates results in one write, not N. */
    QTimer* m_saveTimer;
    void scheduleProfilePictureCacheSave();
};
