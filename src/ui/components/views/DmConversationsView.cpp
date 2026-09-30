#include "DmConversationsView.h"
#include "UnreadBadge.h"

#include <QMenu>
#include <QCoreApplication>

DmConversationsView::DmConversationsView(QWidget* parent) : QTreeView(parent) {
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setIndentation(0);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setContextMenuPolicy(Qt::CustomContextMenu);

    connect(this, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
        if (!idx.isValid()) return;
        QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
        if (peerUserId.isEmpty()) return;
        emit conversationSelected(peerUserId);
    });

    connect(this, &QTreeView::customContextMenuRequested, this, &DmConversationsView::onContextMenuRequested);
}

void DmConversationsView::setConversationsModel(DmConversationsModel* model) {
    setModel(model);
}

void DmConversationsView::drawRow(QPainter* painter, const QStyleOptionViewItem& options, const QModelIndex& index) const {
    QStyleOptionViewItem opt = options;
    const int unread = index.data(DmConversationsModel::UnreadCountRole).toInt();
    if (unread > 0) {
        opt.font.setBold(true);
        opt.fontMetrics = QFontMetrics(opt.font);
    }

    QTreeView::drawRow(painter, opt, index);
    UnreadBadge::paint(painter, opt.rect, unread, opt.font);
}

void DmConversationsView::onContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = indexAt(pos);
    if (!idx.isValid()) return;

    QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
    if (peerUserId.isEmpty()) return;

    // Offered only for a conversation that is running: a switch or a save
    // notice travels inside it.
    const bool active = idx.data(DmConversationsModel::SessionStateRole).toInt()
                        == static_cast<int>(DmConversationsModel::SessionState::Active);
    const bool ephemeral = idx.data(DmConversationsModel::EphemeralRole).toBool();

    QMenu menu(this);
    QAction* historyAction = menu.addAction(QCoreApplication::translate("DmConversationsView",
        ephemeral ? "action.historyOn.text" : "action.historyOff.text"));
    historyAction->setEnabled(active);
    QAction* exportAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.exportConversation.text"));
    // Only what is saved can be exported, so not while any of it is ephemeral.
    exportAction->setEnabled(active && !ephemeral);
    menu.addSeparator();
    QAction* deleteHistoryAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.deleteHistory.text"));
    QAction* endAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.endSession.text"));
    menu.addSeparator();
    QAction* verifyAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.verifyIdentity.text"));

    QAction* chosen = menu.exec(viewport()->mapToGlobal(pos));
    if (chosen == historyAction) {
        emit historyModeRequested(peerUserId, ephemeral);
    } else if (chosen == exportAction) {
        emit exportRequested(peerUserId);
    } else if (chosen == deleteHistoryAction) {
        emit deleteHistoryRequested(peerUserId);
    } else if (chosen == endAction) {
        emit endSessionRequested(peerUserId);
    } else if (chosen == verifyAction) {
        emit verifyIdentityRequested(peerUserId);
    }
}
