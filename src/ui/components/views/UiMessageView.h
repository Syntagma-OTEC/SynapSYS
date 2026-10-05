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
 */

#pragma once

#include <QListView>

class NewMessagesBar;

/**
 * @class UiMessageView
 * @brief List view for messages, held to the bottom and re-measured whenever a message changes size.
 */
class UiMessageView : public QListView {
    Q_OBJECT
public:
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
     */
    void setChannelName(const QString& channelName);

    /** @brief The channel's oldest message is in the list, or it has none: the welcome shows. */
    void historyStartReached();

    /** @return Whether the welcome is shown, above the first message or alone. */
    bool isWelcomeShown() const;

    /**
     * @brief Takes the model, and follows its "new messages" line.
     * @param model The message model.
     */
    void setModel(QAbstractItemModel* model) override;

    /** @brief Scrolls the "new messages" line to the top, or asks for the history it is in. */
    void jumpToNewMessages();

signals:
    /** @brief The first unread message is older than anything loaded; the history above has to come in. */
    void newMessagesAboveWanted();

protected:
    /**
     * @brief Re-measures every item after the view changes width.
     * @param event The resize event.
     */
    void resizeEvent(QResizeEvent* event) override;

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
    /** @brief Whether the newest message is in view, so the list follows it. */
    bool pinned_ = true;

    /** @brief Set while the view moves itself, so that is not taken for the user scrolling. */
    bool pinning_ = false;

    /** @brief Set while the margin above a short list changes, which lays the list out again. */
    bool adjustingMargin_ = false;

    /** @brief See setChannelName(). */
    QString channelName_;

    /** @brief See historyStartReached(). */
    bool startReached_ = false;

    /** @brief Which line the welcome shows, picked when the channel is opened. */
    int welcomeLine_ = 0;

    /** @brief The bar over the top of the list while the first unread message is above it. */
    NewMessagesBar* newBar_ = nullptr;

    /** @brief Shows the bar while the line is out of view above, and hides it otherwise. */
    void updateNewMessagesBar();
};
