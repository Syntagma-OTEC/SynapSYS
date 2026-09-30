/**
 * @file DmConversationsView.h
 * @brief The DM conversation list in the sidebar, with its context menu.
 * @author SashexSRB
 */

#pragma once

#include <QTreeView>
#include "src/ui/components/models/DmConversationsModel.h"

/**
 * @class DmConversationsView
 * @brief Shows the conversation list and turns clicks into requests.
 */
class DmConversationsView : public QTreeView {
    Q_OBJECT
public:
    /**
     * @brief Builds the view without a model.
     * @param parent Parent widget.
     */
    explicit DmConversationsView(QWidget* parent = nullptr);

    /**
     * @brief Attaches the model and wires the selection signals.
     * @param model The conversation list to show.
     */
    void setConversationsModel(DmConversationsModel* model);

signals:
    /**
     * @brief A conversation was clicked.
     * @param peerUserId The conversation to open.
     */
    void conversationSelected(const QString& peerUserId);

    /**
     * @brief The user asked to end a session.
     * @param peerUserId The conversation to close.
     */
    void endSessionRequested(const QString& peerUserId);

    /**
     * @brief The user asked to delete a conversation's history.
     * @param peerUserId The conversation to clear.
     */
    void deleteHistoryRequested(const QString& peerUserId);

    /**
     * @brief Show this conversation's safety number for out-of-band comparison.
     * @param peerUserId The conversation to show it for.
     */
    void verifyIdentityRequested(const QString& peerUserId);

    /**
     * @brief The user asked to switch the conversation's history on or off.
     * @param peerUserId The conversation.
     * @param keep true to keep history from here, false to stop.
     */
    void historyModeRequested(const QString& peerUserId, bool keep);

    /**
     * @brief The user asked to save the conversation to a file.
     * @param peerUserId The conversation.
     */
    void exportRequested(const QString& peerUserId);

protected:
    /**
     * @brief Draws one conversation, in bold with a count pill while it has unseen messages.
     * @param painter The painter to draw with.
     * @param options Style options for the row.
     * @param index The row being drawn.
     */
    void drawRow(QPainter* painter, const QStyleOptionViewItem& options, const QModelIndex& index) const override;

private slots:
    /**
     * @brief Builds and shows the context menu for the row under the cursor.
     * @param pos Where the menu was asked for, in view coordinates.
     */
    void onContextMenuRequested(const QPoint& pos);
};
