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
        HistoryEnabledRole,
    };

    explicit DmConversationsModel(QObject *parent = nullptr);

    void upsertConversation(const QString& peerUserId, const QString& peerUsername);
    void setLastMessagePreview(const QString& peerUserId, const QString& preview, bool markUnread);
    void clearUnread(const QString& peerUserId);
};