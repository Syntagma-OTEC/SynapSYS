/**
 * @file ChannelTreeView.h
 * @brief Tree view for server categories and their channels.
 * @author SashexSRB
 */

#pragma once

#include <QList>
#include <QMetaObject>
#include <QPersistentModelIndex>
#include <QTreeView>

#include <functional>
#include <QTreeView>

class QPainter;
class QStyleOptionViewItem;
class QModelIndex;

/** @brief Draws categories flush and indents the channels beneath them. */
class ChannelTreeView : public QTreeView {
    Q_OBJECT
public:
    /** @brief Builds the tree view. */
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

    /** @brief Marks the thread that is open, beside its channel. @p threadId: The open thread; 0 for none. */
    void setActiveThreadId(quint64 threadId);

    /** @brief Marks the current row instead, category or channel. */
    void setHighlightsCurrent(bool on);

    /** Marks @p row as the open one, whatever ids its model's rows carry (a hub's channels, which repeat between hubs); an invalid row marks none. */
    void setActiveRow(const QModelIndex& row);

    /** @brief As tall as its rows, never scrolling itself: a page that scrolls holds it (the Hubs tab). */
    void setFitsRows(bool on);

    /** @brief Sets the height to the rows' again, at once: after their heights changed without the model saying so. */
    void fitRows();

    /** @brief Follows the new model's rows for setFitsRows(). */
    void setModel(QAbstractItemModel* model) override;

    /** @brief Whether a category folds on a double-click instead of a click. */
    void setFoldsOnDoubleClick(bool on) { foldsOnDoubleClick_ = on; }

    /** @brief Which rows are muted: drawn dimmed, with a crossed bell; a mention count keeps full strength. */
    void setMutedTest(std::function<bool(const QModelIndex&)> test) { mutedTest_ = std::move(test); }

    /** @brief Which categories offer a "+" to make a channel in them. */
    void setCreateTest(std::function<bool(const QModelIndex&)> test);

    /** @return Whether @p index is a category that offers a "+"; its name then leaves room for it. */
    bool offersCreate(const QModelIndex& index) const;

    /** @brief The room a category's "+" takes at the right of its row, with the gap before it. */
    static constexpr int kCreateRoom = 18 + 6 + 4;

    /** @return Where a category's "+" stands in its row's box @p row. */
    static QRect createBox(const QRect& row);

    /** @brief Paints a category's "+" in @p box, @p lit while the pointer is on it. */
    static void paintCreate(QPainter* painter, const QRect& box, bool lit);

signals:
    /** @brief The "+" of a category was used. */
    void createRequested(const QModelIndex& category, const QRect& anchor);

protected:
    /** @brief Follows the row the pointer is over, which a thread's row draws as pointed at itself; tells what a "+" does. */
    bool viewportEvent(QEvent* event) override;

    /** @brief A press on a category's "+" is its own, and neither folds nor moves the current row. */
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

    /** @brief Redraws, so the mark follows the current row. */
    void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;

    /** @brief Draws one row, in bold if it is a category or unread, with its mention count. */
    void drawRow(QPainter* painter,
                 const QStyleOptionViewItem& options,
                 const QModelIndex& index) const override;

private:
    /** @brief See setMutedTest(). */
    std::function<bool(const QModelIndex&)> mutedTest_;

    /** @brief Whether @p index is the row to draw as in use. */
    bool isActive(const QModelIndex& index) const;

    /** @brief See setCreateTest(). */
    std::function<bool(const QModelIndex&)> createTest_;

    /** @brief The "+" of a category's row, in the viewport. */
    QRect createRect(const QModelIndex& category) const;

    /** @brief Whether the "+" of @p category is shown now. */
    bool showsCreate(const QModelIndex& category) const;

    /** @brief The category whose "+" a press began on, until the release. */
    QPersistentModelIndex pressedCreate_;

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

    /** @brief See setActiveRow(). */
    QPersistentModelIndex activeRow_;
    bool rowMarks_ = false;

    /** @brief See setFitsRows(). */
    bool fitsRows_ = false;
    bool fitDue_ = false;
    QList<QMetaObject::Connection> fitWatch_;   ///< The model's signals fitSoon() follows.

    /** @brief fitRows() once the current burst of changes is over. */
    void fitSoon();
};