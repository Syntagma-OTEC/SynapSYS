/**
 * @file DmConversationsModel.h
 * @brief Model behind the DM conversation list in the sidebar.
 * @author SashexSRB
 */

#pragma once

#include <QStandardItemModel>

/** @brief One row per conversation, carrying its peer, preview and state. */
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
        Held = 2     ///< Someone's request, held until they are verified: under Requests, not a conversation yet.
    };

    /** @brief Builds an empty model. */
    explicit DmConversationsModel(QObject *parent = nullptr);

    /** @brief Creates a conversation row, or updates the one already there. */
    void upsertConversation(const QString& peerUserId, const QString& peerUsername, SessionState state, bool ephemeral);

    /** @brief Updates whether one conversation keeps any of its history off disk. */
    void setEphemeral(const QString& peerUserId, bool ephemeral);

    /** @brief Updates one conversation's session state. */
    void setSessionState(const QString& peerUserId, SessionState state);

    /** @brief Updates the preview line under a conversation's name. */
    /** @brief What the row says of a call with @p peerUserId, in place of their status; empty when there is none. */
    void setCallState(const QString& peerUserId, const QString& state);

    void setLastMessagePreview(const QString& peerUserId, const QString& preview, bool markUnread);

    /** @brief Clears a conversation's unread count. */
    void clearUnread(const QString& peerUserId);

    /** @brief Whether a conversation has a row. @return true if it is in the list. */
    bool hasConversation(const QString& peerUserId) const;

    /** @brief A conversation's unread count. @return The count, 0 if it has no row. */
    int unreadCount(const QString& peerUserId) const;

    /** @brief Sets a conversation's unread count outright, as restored at login. */
    void setUnreadCount(const QString& peerUserId, int count);

    /** @brief Renames a conversation, once the roster knows the peer's name. */
    void setPeerName(const QString& peerUserId, const QString& name);

    /** @brief Updates what the roster says about a conversation's peer. */
    void setPeerProfile(const QString& peerUserId, const QString& avatarBase64, int presence, const QString& customStatus);

    /** @return The unread counts of every conversation, added up. */
    int totalUnread() const;

    /** @brief Every conversation in the list. @return Their peer user ids. */
    QStringList peers() const;

    /** @brief Drops a conversation's row. */
    void removeConversation(const QString& peerUserId);

    /** @brief Records the verified state and shows or clears the badge. */
    void setVerified(const QString& peerUserId, bool verified);
};
