#include "DmConversationsModel.h"
#include "src/ui/people/UsersTreeModel.h"
#include <QPixmap>
#include <QPainter>
#include <QIcon>
#include <algorithm>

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
    row->setData(0, UnreadCountRole);
    row->setData(static_cast<int>(state), SessionStateRole);
    row->setData(ephemeral, EphemeralRole);
    row->setData(false, VerifiedRole);

    // Offline until the roster says otherwise.
    row->setData(static_cast<int>(UsersTreeModel::UserStatus::Offline), PeerPresenceRole);
    appendRow(row);
}

void DmConversationsModel::setEphemeral(const QString& peerUserId, bool ephemeral) {
    for (int i = 0; i < rowCount(); ++i) {
        auto* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;

        row->setData(ephemeral, EphemeralRole);
        break;
    }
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
        row->setData(markUnread ? row->data(UnreadCountRole).toInt() + 1 : 0, UnreadCountRole);
        break;
    }
}

void DmConversationsModel::setCallState(const QString& peerUserId, const QString& state) {
    for (int i = 0; i < rowCount(); ++i) {
        auto* row = item(i);
        if (row->data(PeerUserIdRole).toString() == peerUserId) row->setData(state, CallStateRole);
        else if (!row->data(CallStateRole).toString().isEmpty()) row->setData(QString(), CallStateRole);
    }
}

void DmConversationsModel::clearUnread(const QString &peerUserId) {
    for (int i = 0; i < rowCount(); ++i) {
        auto* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;

        row->setData(0, UnreadCountRole);
        break;
    }
}

bool DmConversationsModel::hasConversation(const QString& peerUserId) const {
    for (int i = 0; i < rowCount(); ++i)
        if (item(i)->data(PeerUserIdRole).toString() == peerUserId) return true;
    return false;
}

int DmConversationsModel::unreadCount(const QString& peerUserId) const {
    for (int i = 0; i < rowCount(); ++i)
        if (item(i)->data(PeerUserIdRole).toString() == peerUserId) return item(i)->data(UnreadCountRole).toInt();
    return 0;
}

void DmConversationsModel::setUnreadCount(const QString& peerUserId, int count) {
    for (int i = 0; i < rowCount(); ++i) {
        if (item(i)->data(PeerUserIdRole).toString() != peerUserId) continue;

        item(i)->setData(std::max(0, count), UnreadCountRole);
        return;
    }
}

void DmConversationsModel::setPeerName(const QString& peerUserId, const QString& name) {
    for (int i = 0; i < rowCount(); ++i) {
        QStandardItem* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;

        if (row->text() != name) {
            row->setText(name);
            row->setData(name, PeerUsernameRole);
        }
        return;
    }
}

void DmConversationsModel::setPeerProfile(const QString& peerUserId, const QString& avatarBase64, int presence,
                                          const QString& customStatus) {
    for (int i = 0; i < rowCount(); ++i) {
        QStandardItem* row = item(i);
        if (row->data(PeerUserIdRole).toString() != peerUserId) continue;

        // Only what changed, so a roster that changed nothing repaints nothing.
        if (row->data(PeerAvatarRole).toString() != avatarBase64) row->setData(avatarBase64, PeerAvatarRole);
        if (row->data(PeerPresenceRole).toInt() != presence) row->setData(presence, PeerPresenceRole);
        if (row->data(PeerCustomStatusRole).toString() != customStatus) row->setData(customStatus, PeerCustomStatusRole);
        return;
    }
}

int DmConversationsModel::totalUnread() const {
    int total = 0;
    for (int i = 0; i < rowCount(); ++i) total += item(i)->data(UnreadCountRole).toInt();
    return total;
}

QStringList DmConversationsModel::peers() const {
    QStringList out;
    for (int i = 0; i < rowCount(); ++i) out << item(i)->data(PeerUserIdRole).toString();
    return out;
}

void DmConversationsModel::removeConversation(const QString& peerUserId) {
    for (int i = 0; i < rowCount(); ++i) {
        if (item(i)->data(PeerUserIdRole).toString() != peerUserId) continue;

        removeRow(i);
        break;
    }
}


namespace {
    // Drawn rather than shipped as an asset, and deliberately quiet: an unchecked
    // conversation is the normal case, not a warning state.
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