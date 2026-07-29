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

    signals:
    void editRequested(const QModelIndex& index);
    void deleteRequested(const QModelIndex& index);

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
    void ensureContentLayout(const QModelIndex& index, const QString& content, const QFont& font, int availableWidth) const;

    // single-slot cache: valid only for the most recently laid-out row.
    // sizeHint() and paint() are called back-to-back for the same row by
    // the view, so this covers the common case without needing a full
    // QCache/eviction policy. Invalidated implicitly whenever any key
    // (index/width/content/font) differs from what's cached.
    mutable QPersistentModelIndex m_cachedIndex;
    mutable int                   m_cachedWidth = -1;
    mutable QString               m_cachedContent;
    mutable QFont                 m_cachedFont;
    mutable std::unique_ptr<QTextLayout> m_cachedTextLayout;
    mutable QSize                 m_cachedContentSize;

    // Returns the rect for the edit button
    QRect editButtonRect(const QRect& itemRect) const;
    // Returns the rect for the delete button
    QRect deleteButtonRect(const QRect& itemRect) const;

    bool canEdit(const QModelIndex& index) const;
    bool canDelete(const QModelIndex& index) const;
};
