/**
 * @file MessagesList.h
 * @brief The left column's Messages tab: Requests and the conversations; New message sits on the middle header (ChannelBar::newMessageButton()).
 * @author SashexSRB
 */

#pragma once

#include "RequestsRow.h"
#include <QFrame>

class DmConversationsView;
class QLabel;
class QPushButton;

/** @brief The Messages tab's card: the Friends row, the Requests row, DIRECT MESSAGES and the conversation list. */
class MessagesList : public QFrame {
    Q_OBJECT
public:
    /** @brief Builds the card around @p conversations. */
    explicit MessagesList(DmConversationsView* conversations, QWidget* parent = nullptr);

    /** @brief How many friends show online or away, for the Friends row's "n online"; below 0 hides the row. */
    void setFriendsOnline(int count);

    /** @brief Whether the Friends page is open. */
    void setFriendsChosen(bool chosen);

    /** @return The Friends row, for the UI harness. */
    RequestsRow* friendsRow() const { return friends_; }

    /** @brief How many requests are held, for the Requests row's pill. */
    void setRequestCount(int count);

    /** @brief Whether the Requests view is open. */
    void setRequestsChosen(bool chosen);

    /** @return The Requests row, for the UI harness. */
    RequestsRow* requestsRow() const { return requests_; }

    /** @brief Sets the words again after a change of language. */
    void retranslate();

signals:
    /** @brief The Requests row was clicked. */
    void requestsClicked();

    /** @brief The Friends row was clicked. */
    void friendsClicked();

protected:
    void changeEvent(QEvent* event) override;

private:
    RequestsRow* friends_ = nullptr;
    int friendsOnline_ = -1;
    RequestsRow* requests_ = nullptr;
    QLabel* heading_ = nullptr;
};
