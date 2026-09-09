/**
* @file UiMessageDelegate.h
 * @brief Custom item delegate for rendering chat messages with avatars, usernames, timestamps, and content.
 * @author SashexSRB
 */

#pragma once

#include <QStyledItemDelegate>
#include <QPersistentModelIndex>
#include <QTextLayout>
#include <QPoint>
#include <QCache>
#include <QFont>
#include <QSet>
#include <memory>

/**
 * @class UiMessageDelegate
 * @brief Custom delegate to render messages in a QListView with styled avatars, usernames, timestamps, and wrapped text content.
 */
class UiMessageDelegate : public QStyledItemDelegate {
    Q_OBJECT

public:
    using QStyledItemDelegate::QStyledItemDelegate;

    /**
     * @brief Paints a single message item including avatar, username, timestamp, and message content.
     *
     * @param painter Pointer to the QPainter used for drawing.
     * @param option Style options for the view item.
     * @param index Model index representing the message item.
     */
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    /**
     * @brief Calculates the size hint for a message item.
     *
     * Determines the height of the item based on avatar size, text metrics for username and content,
     * and padding, so that the view can properly layout the item.
     *
     * @param option Style options for the view item.
     * @param index Model index representing the message item.
     * @return QSize Suggested size for the message item.
     */
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    /**
 * @brief Sets the username of the currently logged-in user.
 *        Used to show edit/delete buttons only on own messages.
 */
    void setCurrentUsername(const QString& username) { currentUsername_ = username; }

    /**
     * @brief Sets the role of the currently logged-in user.
     *        Admins see delete on all messages.
     */
    void setCurrentRole(const QString& role) { currentRole_ = role; }

    /**
     * @brief Sets the index currently being hovered.
     *        Called from the view's mouseMoveEvent.
     */
    void setHoveredIndex(const QModelIndex& index) { hoveredIndex_ = index; }

    void setDmContext(bool isDm) { isDmContext_ = isDm; }

    void setBulkModeActive(bool active) { bulkModeActive_ = active; }
    void setCheckedIds(const QSet<QString>* checkedIds) { checkedIds_ = checkedIds; }

    /** @brief Currently hovered index, so callers can repaint just the old + new rows */
    QModelIndex hoveredIndex() const {return hoveredIndex_;}

    signals:
    void editRequested(const QModelIndex& index);
    void deleteRequested(const QModelIndex& index);
    void checkToggled(const QModelIndex& index);

protected:
    bool editorEvent(QEvent* event, QAbstractItemModel* model,
                     const QStyleOptionViewItem& option,
                     const QModelIndex& index) override;

private:
    QString     currentUsername_;
    QString     currentRole_;
    QModelIndex hoveredIndex_;

    // shared layout/width computation so sizeHint() and paint() agree exactly
    int availableContentWidth(const QRect& rect) const;
    QFont contentFontFor(const QStyleOptionViewItem& option, bool isDeleted) const;

    /**
     * @brief One entry per distinct (message, width) layout.
     *
     * A single-slot cache isn't enough here: one viewport repaint paints
     * every visible row in sequence, so a "most recently laid out" slot
     * gets overwritten by the next row before it's ever reused — every row
     * in the viewport ends up a guaranteed cache miss on every repaint.
     * Keying by message ID (stable across row-index shifts from prepend/
     * insert) and width lets every visible row's layout actually survive
     * across repeated repaints — the common case while scrolling or hovering,
     * where the same rows get repainted many times with nothing changed.
     */
    struct CachedLayout {
        QString content;
        QFont font;
        QSize size;
        QTextLayout layout;
    };
    CachedLayout* ensureContentLayout(const QModelIndex& index, const QString& content, const QFont& font, int availableWidth) const;
    mutable QCache<QString, CachedLayout> m_layoutCache{300};

    // Returns the rect for the edit button
    QRect editButtonRect(const QRect& itemRect) const;
    // Returns the rect for the delete button
    QRect deleteButtonRect(const QRect& itemRect) const;

    bool canEdit(const QModelIndex& index) const;
    bool canDelete(const QModelIndex& index) const;
    bool isDmContext_ = false;

    bool bulkModeActive_ = false;
    const QSet<QString>* checkedIds_ = nullptr;
    int leftOffset() const { return bulkModeActive_ ? 28 : 0; }
    QRect checkboxRect(const QRect& itemRect) const;
};
