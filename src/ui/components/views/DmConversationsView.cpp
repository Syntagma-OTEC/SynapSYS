#include "DmConversationsView.h"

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

void DmConversationsView::onContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = indexAt(pos);
    if (!idx.isValid()) return;

    QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
    if (peerUserId.isEmpty()) return;

    QMenu menu(this);
    QAction* deleteHistoryAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.deleteHistory.text"));
    QAction* endAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.endSession.text"));
    menu.addSeparator();
    QAction* verifyAction = menu.addAction(QCoreApplication::translate("DmConversationsView", "action.verifyIdentity.text"));

    QAction* chosen = menu.exec(viewport()->mapToGlobal(pos));
    if (chosen == deleteHistoryAction) {
        emit deleteHistoryRequested(peerUserId);
    } else if (chosen == endAction) {
        emit endSessionRequested(peerUserId);
    } else if (chosen == verifyAction) {
        emit verifyIdentityRequested(peerUserId);
    }
}
