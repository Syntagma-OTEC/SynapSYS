/**
 * @file UiMessageView.h
 * @brief The list of messages: newest at the bottom, a welcome when there are none.
 * @author SashexSRB
 *
 * Messages sit against the bottom of the list, as a conversation reads, even
 * when there are only a few. While the newest message is in view the list
 * stays on it, whatever changes size above. Where a channel's history
 * starts, its name stands over a line picked at random: above its first
 * message, or alone while there is none. While the first unread message is
 * above what is in view, a bar across the top says so and jumps to it.
 *
 * Opened at a message from the past, the list is detached: it shows that
 * stretch, does not follow the bottom, asks for the next stretch when it is
 * scrolled to its end, and a bar along the bottom leads back to the present.
 */

#pragma once

#include "src/model/ChannelType.h"

#include <QListView>
#include <QPointer>

class QTimer;

class NewMessagesBar;
class PresentBar;
class UiMessageDelegate;

/**
 * @class UiMessageView
 * @brief List view for messages, held to the bottom and re-measured whenever a message changes size.
 */
class UiMessageView : public QListView {
    Q_OBJECT
public:
    /** @return The delegate it was bound with (its own rows'), whichever model it shows now. */
    UiMessageDelegate* ownDelegate() const { return ownDelegate_; }

    /** @brief Scrolls @p index to the middle and lights it for a moment. */
    void flash(const QModelIndex& index);

    /** @brief See ownDelegate(); set once, by the list's binding. */
    void setOwnDelegate(UiMessageDelegate* delegate) { if (!ownDelegate_) ownDelegate_ = delegate; }

    /**
     * @brief Reads from the top, as a page does, rather than holding a short list against the bottom
     *        as a conversation does: a forum post with its replies.
     */
    void setTopAligned(bool top);

    /**
     * @brief Builds the view, scrolling by the pixel and held to the bottom.
     * @param parent Parent widget.
     */
    explicit UiMessageView(QWidget* parent = nullptr);

    /**
     * @brief The channel shown, for its welcome.
     *
     * The welcome waits for historyStartReached(), so it is never shown over
     * a message that has older ones above it still to come.
     *
     * @param channelName Its name; empty for a conversation or no channel, which have none.
     * @param type Its kind, whose glyph the welcome shows.
     */
    void setChannelName(const QString& channelName,
                        synapsys::model::ChannelType type = synapsys::model::ChannelType::Text);

    /** @brief The channel's oldest message is in the list, or it has none: the welcome shows. */
    void historyStartReached();

    /** @brief The list is about to show another stretch: no welcome until its start is reached again. */
    void historyStartUnknown();

    /** @return Whether the welcome is shown, above the first message or alone. */
    bool isWelcomeShown() const;

    /**
     * @brief Takes the model, and follows its "new messages" line.
     * @param model The message model.
     */
    void setModel(QAbstractItemModel* model) override;

    /** @brief Scrolls the "new messages" line to the top, or asks for the history it is in. */
    void jumpToNewMessages();

    /**
     * @brief Shows a stretch of the past, or the present again.
     * @param detached true while newer messages exist than those loaded.
     */
    void setDetached(bool detached);

    /** @return Whether a stretch of the past is shown. */
    bool isDetached() const { return detached_; }

    /** @return Whether the view sits at its newest message and follows it, rather than being read further up. */
    bool followsNewest() const { return pinned_ && !detached_; }

    /** @brief Lays the rows out again once control returns to the event loop, however often it is asked for before then. */
    void scheduleRelayout() { scheduleDelayedItemsLayout(); }

signals:
    /** @brief The first unread message is older than anything loaded; the history above has to come in. */
    void newMessagesAboveWanted();

    /** @brief Detached, and scrolled to the end of what is loaded: the next stretch is wanted. */
    void newerWanted();

    /** @brief The bar back to the present was clicked. */
    void presentWanted();

    /** @brief A message was Alt+clicked: its channel is to be unread again from it on. */
    void markUnreadClicked(const QModelIndex& index);

protected:
    /**
     * @brief Re-measures every item after the view changes width.
     * @param event The resize event.
     */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief Alt+click on a message asks for it to be unread again; any other press goes on as usual. */
    void mousePressEvent(QMouseEvent* event) override;

    /** @brief Keeps a list shorter than the view against its bottom. */
    void updateGeometries() override;

    /**
     * @brief Re-measures the list when a message changes in a way that changes its height.
     * @param topLeft First changed message.
     * @param bottomRight Last changed message.
     * @param roles What changed; empty for everything.
     */
    void dataChanged(const QModelIndex& topLeft, const QModelIndex& bottomRight,
                     const QList<int>& roles = QList<int>()) override;

    /**
     * @brief Paints the messages, or the welcome over an empty channel.
     * @param event The paint event.
     */
    void paintEvent(QPaintEvent* event) override;

    /**
     * @brief Repaints the welcome in the new language.
     * @param event The change event.
     */
    void changeEvent(QEvent* event) override;

private:
    UiMessageDelegate* ownDelegate_ = nullptr;   ///< See ownDelegate().
    QTimer* flashTimer_ = nullptr;
    QPointer<UiMessageDelegate> flashed_;        ///< The rows that light the flashed one.
    /** @brief Whether the newest message is in view, so the list follows it. */
    bool pinned_ = true;

    /** @brief Set while the view moves itself, so that is not taken for the user scrolling. */
    bool pinning_ = false;

    /** @brief Set while the margin above a short list changes, which lays the list out again. */
    bool adjustingMargin_ = false;

    /** @brief Set while the list lays itself out; a resize that comes of it waits until that is over. */
    bool layingOut_ = false;

    /** @brief See setTopAligned(). */
    bool topAligned_ = false;

    /** @brief See setChannelName(). */
    QString channelName_;
    synapsys::model::ChannelType channelType_ = synapsys::model::ChannelType::Text;

    /** @brief See historyStartReached(). */
    bool startReached_ = false;

    /** @brief Which line the welcome shows, picked when the channel is opened. */
    int welcomeLine_ = 0;

    /** @brief The bar over the top of the list while the first unread message is above it. */
    NewMessagesBar* newBar_ = nullptr;

    /** @brief See setDetached(). */
    bool detached_ = false;

    /** @brief The bar along the bottom while detached. */
    PresentBar* presentBar_ = nullptr;

    /** @brief Space under the newest message, and under the bar while there is one. */
    int bottomGap() const;

    /**
     * @return Room on the right for the scroll bar while it is hidden, so the messages are
     * as wide with it as without it.
     */
    int scrollGutter() const;

    /** @brief Puts the bar back to the present along the bottom of the list. */
    void placePresentBar();

    /** @brief Shows the bar while the line is out of view above, and hides it otherwise. */
    void updateNewMessagesBar();
};
