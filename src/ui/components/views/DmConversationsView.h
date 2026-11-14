/**
 * @file DmConversationsView.h
 * @brief The DM conversation list in the sidebar, with its context menu.
 *
 * Rows are painted by DmConversationsDelegate: the peer's picture and
 * presence, their name and their custom status.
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

    /** @return How many held requests the model has (rows the list does not show; the Requests view's cards). */
    int heldCount() const { return heldCount_; }

    /** @return Whose requests are held, in the model's order. */
    QStringList heldPeers() const;

signals:
    /**
     * @brief A conversation was clicked.
     * @param peerUserId The conversation to open.
     */
    void conversationSelected(const QString& peerUserId);

    /** @brief A request held until verified was picked, or "Verify to accept" in its menu (17b). */
    void heldRequestSelected(const QString& peerUserId);

    /** @brief "Decline request" in a held request's menu (17b); "Delete" for one from a linked server (17g-2). */
    void heldRequestDeclined(const QString& peerUserId);

    /** @brief "Accept" in the menu of a held request from a linked server (17g-2). */
    void heldRequestAccepted(const QString& peerUserId);

    /**
     * @brief The user asked to end a session.
     * @param peerUserId The conversation to close.
     */
    void endSessionRequested(const QString& peerUserId);

    /** @brief "Cancel request" on a Pending row (17g-3b): a request this account sent, not answered yet. */
    void cancelRequestRequested(const QString& peerUserId);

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

    /**
     * @brief The unseen messages across every conversation changed.
     * @param total How many there are now.
     */
    void unreadTotalChanged(int total);

    /** @brief How many requests are held changed (17g-2b): the Requests row's pill. */
    void heldCountChanged(int count);

private slots:
    /**
     * @brief Builds and shows the context menu for the row under the cursor.
     * @param pos Where the menu was asked for, in view coordinates.
     */
    void onContextMenuRequested(const QPoint& pos);

private:
    /** @brief Hides the held requests' rows and shows the others; counts them. */
    void refreshHeldRows();

    int heldCount_ = 0;

    /** @brief Accept or Delete, for a held request from a linked server (17g-2), at @p globalPos. */
    void remoteHeldMenu(const QString& peerUserId, const QPoint& globalPos);
};
