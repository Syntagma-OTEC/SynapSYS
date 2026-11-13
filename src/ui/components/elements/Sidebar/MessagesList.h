/**
 * @file MessagesList.h
 * @brief The left column's Messages tab (17g-2b, board PlexusDMSidebar): New message, Requests, the conversations.
 * @author SashexSRB
 */

#pragma once

#include <QAbstractButton>
#include <QFrame>

class DmConversationsView;
class QLabel;
class QPushButton;

/**
 * @class RequestsRow
 * @brief "Requests" with its envelope and the count of held requests in a pill; marked while the Requests view is open.
 */
class RequestsRow : public QAbstractButton {
    Q_OBJECT
public:
    explicit RequestsRow(QWidget* parent = nullptr);

    /** @brief How many requests are held; no pill at 0. */
    void setCount(int count);
    int count() const { return count_; }

    /** @brief Whether the Requests view is the open page: drawn as the open channel is. */
    void setChosen(bool chosen);
    bool chosen() const { return chosen_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int count_ = 0;
    bool chosen_ = false;
    bool hovered_ = false;
};

/**
 * @class MessagesList
 * @brief The Messages tab's card: "New message" on top, the Requests row, DIRECT MESSAGES and the conversation list.
 *
 * The conversation list is the form's own DmConversationsView, moved in here; held requests are not rows of it
 * any more (they are the Requests view's cards).
 */
class MessagesList : public QFrame {
    Q_OBJECT
public:
    /**
     * @brief Builds the card around @p conversations.
     * @param conversations The conversation list (it becomes this card's child).
     * @param parent Parent widget.
     */
    explicit MessagesList(DmConversationsView* conversations, QWidget* parent = nullptr);

    /** @brief How many requests are held, for the Requests row's pill. */
    void setRequestCount(int count);

    /** @brief Whether the Requests view is open. */
    void setRequestsChosen(bool chosen);

    /** @return The "New message" button, for the UI harness. */
    QPushButton* newMessageButton() const { return newMessage_; }

    /** @return The Requests row, for the UI harness. */
    RequestsRow* requestsRow() const { return requests_; }

    /** @brief Sets the words again after a change of language. */
    void retranslate();

signals:
    /** @brief "New message" was clicked. */
    void newMessageClicked();

    /** @brief The Requests row was clicked. */
    void requestsClicked();

protected:
    void changeEvent(QEvent* event) override;

private:
    QPushButton* newMessage_ = nullptr;
    RequestsRow* requests_ = nullptr;
    QLabel* heading_ = nullptr;
};
