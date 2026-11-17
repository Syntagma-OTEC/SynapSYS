/**
 * @file MessagesList.h
 * @brief The left column's Messages tab (17g-2b, board PlexusDMSidebar): Requests and the conversations; New message
 *        sits on the middle header since 17g-3b (ChannelBar::newMessageButton()).
 * @author SashexSRB
 */

#pragma once

#include <QAbstractButton>
#include <QFont>
#include <QFrame>

class DmConversationsView;
class QLabel;
class QPushButton;

/**
 * @class RequestsRow
 * @brief "Requests" with its envelope and the count of held requests in a pill; marked while the Requests view is open.
 *        The Friends row (17h) is one too: the friends glyph and "n online" muted at its right end.
 */
class RequestsRow : public QAbstractButton {
    Q_OBJECT
public:
    explicit RequestsRow(QWidget* parent = nullptr);

    /** @brief The glyph before the word: an icon's name (17h); "mail" unless set. */
    void setGlyph(const QString& icon);

    /** @brief Muted words at the right end where no pill is (17h: the Friends row's "3 online"); empty for none. */
    void setNote(const QString& note);
    QString note() const { return note_; }

    /** @brief How many requests are held; no pill at 0. */
    void setCount(int count);
    int count() const { return count_; }

    /** @brief Whether the Requests view is the open page: drawn as the open channel is. */
    void setChosen(bool chosen);
    bool chosen() const { return chosen_; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    /** @return The font its word is drawn in: a channel row's (Body, 17g-4b). */
    QFont wordsFont() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    int count_ = 0;
    QString glyph_ = QStringLiteral("mail");
    QString note_;
    bool chosen_ = false;
    bool hovered_ = false;
};

/**
 * @class MessagesList
 * @brief The Messages tab's card: the Friends row (17h), the Requests row, DIRECT MESSAGES and the conversation list.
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

    /** @brief How many friends show online or away, for the Friends row's "n online" (17h); below 0 hides the row. */
    void setFriendsOnline(int count);

    /** @brief Whether the Friends page is open (17h). */
    void setFriendsChosen(bool chosen);

    /** @return The Friends row (17h), for the UI harness. */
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

    /** @brief The Friends row was clicked (17h). */
    void friendsClicked();

protected:
    void changeEvent(QEvent* event) override;

private:
    RequestsRow* friends_ = nullptr;
    int friendsOnline_ = -1;
    RequestsRow* requests_ = nullptr;
    QLabel* heading_ = nullptr;
};
