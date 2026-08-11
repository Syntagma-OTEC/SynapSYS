#include "DmConversationsModel.h"

DmConversationsModel::DmConversationsModel(QObject* parent) : QStandardItemModel(parent) {
    setColumnCount(1);
}

void DmConversationsModel::upsertConversation(const QString& peerUserId, const QString& peerUsername, SessionState state, bool ephemeral) {
    for (int i = 0; i < rowCount(); ++i) {
        if (item(i)->data(PeerUserIdRole).toString() == peerUserId) return;
    }
    auto* row = new QStandardItem(peerUsername);
    row->setEditable(false);
    row->setData(peerUserId, PeerUserIdRole);
    row->setData(peerUsername, PeerUsernameRole);
    row->setData(QString(), LastMessagePreviewRole);
    row->setData(false, UnreadRole);
    row->setData(static_cast<int>(state), SessionStateRole);
    row->setData(ephemeral, EphemeralRole);
    appendRow(row);
}

void DmConversationsModel::setSessionState(const QString& peerUserId, SessionState state) {
    for (int i = 0; i < rowCount(); ++i) {
        auto* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;
        row->setData(static_cast<int>(state), SessionStateRole);
        break;
    }
}

void DmConversationsModel::setLastMessagePreview(const QString &peerUserId, const QString &preview, bool markUnread) {
    for (int i = 0; i < rowCount(); ++i) {
        auto* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;
        row->setData(preview, LastMessagePreviewRole);
        row->setData(markUnread, UnreadRole);
        break;
    }
}

void DmConversationsModel::clearUnread(const QString &peerUserId) {
    for (int i = 0; i < rowCount(); ++i) {
        auto* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;
        row->setData(false, UnreadRole);
        break;
    }
}

void DmConversationsModel::removeConversation(const QString& peerUserId) {
    for (int i = 0; i < rowCount(); ++i) {
        if (item(i)->data(PeerUserIdRole).toString() != peerUserId) continue;
        removeRow(i);
        break;
    }
}