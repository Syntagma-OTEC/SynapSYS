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
}

void DmConversationsView::setConversationsModel(DmConversationsModel* model) {
    setModel(model);
}