/**
 * @file ChannelTreeView.h
 * @brief Tree view for server categories and their channels.
 * @author SashexSRB
 */

#pragma once

#include <QPersistentModelIndex>
#include <QTreeView>

#include <functional>
#include <QTreeView>

class QPainter;
class QStyleOptionViewItem;
class QModelIndex;

/**
 * @class ChannelTreeView
 * @brief Draws categories flush and indents the channels beneath them.
 *
 * A channel with something unread is drawn in bold, and one that mentions
 * the logged-in account carries a count pill; see UnreadBadge.
 *
 * Nothing is ever selected in it: a click opens a channel, or a category
 * folds. Which row is the one in use is said by setActiveChannelId() or
 * setHighlightsCurrent(), and that row is drawn as the theme draws a
 * selection.
 */
class ChannelTreeView : public QTreeView {
public:
    /**
     * @brief Builds the tree view.
     * @param parent Parent widget.
     */
    explicit ChannelTreeView(QWidget* parent = nullptr);

    /**
     * @brief Marks the channel that is open.
     *
     * By id rather than by row, so the mark stays through the tree being
     * rebuilt, as it is on every change and every reconnect.
     *
     * @param channelId The open channel; 0 for none, as in a conversation.
     */
    void setActiveChannelId(quint64 channelId);

    /**
     * @brief Marks the thread that is open, beside its channel.
     * @param threadId The open thread; 0 for none.
     */
    void setActiveThreadId(quint64 threadId);

    /**
     * @brief Marks the current row instead, category or channel.
     *
     * For a tree whose current row is what the page beside it edits.
     *
     * @param on Whether the current row is the marked one.
     */
    void setHighlightsCurrent(bool on);

    /**
     * @brief Whether a category folds on a double-click instead of a click.
     *
     * For a tree where a click picks the category to edit; the channel list
     * of the chat folds on a click.
     *
     * @param on true for a double-click.
     */
    void setFoldsOnDoubleClick(bool on) { foldsOnDoubleClick_ = on; }

    /**
     * @brief Which rows are muted: drawn dimmed, with a crossed bell; a mention count keeps full strength.
     * @param test Given a row, whether it is muted; empty for none.
     */
    void setMutedTest(std::function<bool(const QModelIndex&)> test) { mutedTest_ = std::move(test); }

protected:
    /** @brief Follows the row the pointer is over, which a thread's row draws as pointed at itself. */
    bool viewportEvent(QEvent* event) override;

    /** @brief Redraws, so the mark follows the current row. */
    void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;

    /**
     * @brief Draws one row, in bold if it is a category or unread, with its mention count.
     * @param painter The painter to draw with.
     * @param options Style options for the row.
     * @param index The row being drawn.
     */
    void drawRow(QPainter* painter,
                 const QStyleOptionViewItem& options,
                 const QModelIndex& index) const override;

private:
    /** @brief See setMutedTest(). */
    std::function<bool(const QModelIndex&)> mutedTest_;

    /** @brief Whether @p index is the row to draw as in use. */
    bool isActive(const QModelIndex& index) const;

    /** @brief See setActiveChannelId(). */
    quint64 activeChannelId_ = 0;
    /** @brief The row under the pointer; invalid when it is over none. */
    QPersistentModelIndex hovered_;

    /** @brief See setActiveThreadId(). */
    quint64 activeThreadId_ = 0;

    /** @brief See setHighlightsCurrent(). */
    bool highlightsCurrent_ = false;

    /** @brief See setFoldsOnDoubleClick(). */
    bool foldsOnDoubleClick_ = false;
};