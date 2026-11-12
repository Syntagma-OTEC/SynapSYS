/**
 * @file DmConversationsModel.h
 * @brief Model behind the DM conversation list in the sidebar.
 * @author SashexSRB
 */

#pragma once

#include <QStandardItemModel>

/**
 * @class DmConversationsModel
 * @brief One row per conversation, carrying its peer, preview and state.
 */
class DmConversationsModel : public QStandardItemModel {
    Q_OBJECT
public:
    /** @brief Data roles carried by each conversation row. */
    enum DmDataRoles {
        PeerUserIdRole = Qt::UserRole + 1, ///< The peer's user id.
        PeerUsernameRole,                  ///< The peer's display name.
        LastMessagePreviewRole,            ///< Text shown under the name.
        UnreadCountRole,                   ///< How many messages arrived unseen, as an int.
        SessionStateRole,                  ///< Whether the session is pending or active.
        EphemeralRole,                     ///< Whether the conversation keeps no history.
        VerifiedRole,                      ///< Whether the safety number was confirmed.
        PeerAvatarRole,                    ///< The peer's avatar as base64, empty until the roster has it.
        PeerPresenceRole,                  ///< The peer's presence, as a UsersTreeModel::UserStatus.
        PeerCustomStatusRole,              ///< The peer's custom status, empty for none.
        CallStateRole                      ///< A call with them, as the row says it ("Calling you…"); empty for none.
    };

    /** @brief How far along a conversation's handshake is. */
    enum class SessionState {
        Pending = 0, ///< A request is out, but no session exists yet.
        Active = 1,  ///< A session exists and messages can be sent.
        Held = 2     ///< Someone's request, held until they are verified (17b): under Requests, not a conversation yet.
    };

    /**
     * @brief Builds an empty model.
     * @param parent Qt parent object.
     */
    explicit DmConversationsModel(QObject *parent = nullptr);

    /**
     * @brief Creates a conversation row, or updates the one already there.
     * @param peerUserId The conversation's peer.
     * @param peerUsername The name to show.
     * @param state The session state to show.
     * @param ephemeral Whether the conversation keeps no history.
     */
    void upsertConversation(const QString& peerUserId, const QString& peerUsername, SessionState state, bool ephemeral);

    /**
     * @brief Updates whether one conversation keeps any of its history off disk.
     * @param peerUserId The conversation to update.
     * @param ephemeral Whether it does.
     */
    void setEphemeral(const QString& peerUserId, bool ephemeral);

    /**
     * @brief Updates one conversation's session state.
     * @param peerUserId The conversation to update.
     * @param state The state to show.
     */
    void setSessionState(const QString& peerUserId, SessionState state);

    /**
     * @brief Updates the preview line under a conversation's name.
     * @param peerUserId The conversation to update.
     * @param preview The text to show.
     * @param markUnread true to count the message as unseen; false, for one you
     *        sent or are looking at, clears the count.
     */
    /** @brief What the row says of a call with @p peerUserId, in place of their status; empty when there is none. */
    void setCallState(const QString& peerUserId, const QString& state);

    void setLastMessagePreview(const QString& peerUserId, const QString& preview, bool markUnread);

    /**
     * @brief Clears a conversation's unread count.
     * @param peerUserId The conversation to clear.
     */
    void clearUnread(const QString& peerUserId);

    /**
     * @brief Whether a conversation has a row.
     * @param peerUserId The conversation.
     * @return true if it is in the list.
     */
    bool hasConversation(const QString& peerUserId) const;

    /**
     * @brief A conversation's unread count.
     * @param peerUserId The conversation.
     * @return The count, 0 if it has no row.
     */
    int unreadCount(const QString& peerUserId) const;

    /**
     * @brief Sets a conversation's unread count outright, as restored at login.
     * @param peerUserId The conversation.
     * @param count The count.
     */
    void setUnreadCount(const QString& peerUserId, int count);

    /**
     * @brief Renames a conversation, once the roster knows the peer's name.
     * @param peerUserId The conversation.
     * @param name The name to show.
     */
    void setPeerName(const QString& peerUserId, const QString& name);

    /**
     * @brief Updates what the roster says about a conversation's peer.
     * @param peerUserId The conversation.
     * @param avatarBase64 Their avatar, or empty.
     * @param presence Their presence, as a UsersTreeModel::UserStatus.
     * @param customStatus Their custom status, or empty.
     */
    void setPeerProfile(const QString& peerUserId, const QString& avatarBase64, int presence, const QString& customStatus);

    /** @return The unread counts of every conversation, added up. */
    int totalUnread() const;

    /**
     * @brief Every conversation in the list.
     * @return Their peer user ids.
     */
    QStringList peers() const;

    /**
     * @brief Drops a conversation's row.
     * @param peerUserId The conversation to remove.
     */
    void removeConversation(const QString& peerUserId);

    /**
     * @brief Records the verified state and shows or clears the badge.
     * @param peerUserId The conversation to update.
     * @param verified Whether the safety number was confirmed.
     */
    void setVerified(const QString& peerUserId, bool verified);
};
