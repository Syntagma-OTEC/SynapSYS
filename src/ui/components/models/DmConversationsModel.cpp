#include "DmConversationsModel.h"
#include <QPixmap>
#include <QPainter>
#include <QIcon>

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
    row->setData(false, VerifiedRole);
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


namespace {
    /**
     * @brief A small tick, drawn once rather than shipped as an asset.
     *
     * Deliberately quiet: this marks a conversation the user has checked, and
     * an unchecked one is the normal case rather than a warning state.
     */
    QIcon verifiedBadge() {
        static QIcon icon = [] {
            QPixmap pix(14, 14);
            pix.fill(Qt::transparent);
            QPainter p(&pix);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor(92, 168, 108), 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(3, 7, 6, 10);
            p.drawLine(6, 10, 11, 4);
            return QIcon(pix);
        }();
        return icon;
    }
}

void DmConversationsModel::setVerified(const QString& peerUserId, bool verified) {
    for (int i = 0; i < rowCount(); ++i) {
        QStandardItem* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;

        row->setData(verified, VerifiedRole);
        row->setIcon(verified ? verifiedBadge() : QIcon());
        return;
    }
}