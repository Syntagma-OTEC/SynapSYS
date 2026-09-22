#pragma once

#include <QTreeView>
#include "src/ui/components/models/DmConversationsModel.h"

class DmConversationsView : public QTreeView {
    Q_OBJECT
public:
    explicit DmConversationsView(QWidget* parent = nullptr);

    void setConversationsModel(DmConversationsModel* model);

signals:
    void conversationSelected(const QString& peerUserId);
    void endSessionRequested(const QString& peerUserId);
    void deleteHistoryRequested(const QString& peerUserId);

    /** @brief Show this conversation's safety number for out-of-band comparison. */
    void verifyIdentityRequested(const QString& peerUserId);

private slots:
    void onContextMenuRequested(const QPoint& pos);
};