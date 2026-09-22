#pragma once

#include <QStandardItemModel>

class DmConversationsModel : public QStandardItemModel {
    Q_OBJECT
public:
    enum DmDataRoles {
        PeerUserIdRole = Qt::UserRole + 1,
        PeerUsernameRole,
        LastMessagePreviewRole,
        UnreadRole,
        SessionStateRole,
        EphemeralRole,
        VerifiedRole
    };

    enum class SessionState { Pending = 0, Active = 1 };

    explicit DmConversationsModel(QObject *parent = nullptr);

    void upsertConversation(const QString& peerUserId, const QString& peerUsername, SessionState state, bool ephemeral);
    void setSessionState(const QString& peerUserId, SessionState state);
    void setLastMessagePreview(const QString& peerUserId, const QString& preview, bool markUnread);
    void clearUnread(const QString& peerUserId);
    void removeConversation(const QString& peerUserId);

    /** @brief Records the verified state and shows or clears the badge. */
    void setVerified(const QString& peerUserId, bool verified);
};