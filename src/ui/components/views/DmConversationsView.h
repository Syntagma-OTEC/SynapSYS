#pragma once

#include <QTreeView>
#include "src/ui/components/models/DmConversationsModel.h"

class DmConversationsView : public QTreeView {
    Q_OBJECT
public:
    explicit DmConversationsView(QWidget* parent = nullptr) : QTreeView(parent) {
        setRootIsDecorated(false);
        setHeaderHidden(true);
        setIndentation(0);
        setEditTriggers(QAbstractItemView::NoEditTriggers);
        setSelectionMode(QAbstractItemView::SingleSelection);

        connect(this, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
            if (!idx.isValid()) return;
            QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
            if (peerUserId.isEmpty()) return;
            emit conversationSelected(peerUserId);
        });
    }

    void setConversationsModel(DmConversationsModel* model) {
        setModel(model);
    }

    signals:
        void conversationSelected(const QString& peerUserId);
};