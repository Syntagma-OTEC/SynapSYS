/**
 * @file MessageCardDelegate.h
 * @brief A message as a card in a list: where and when, who and what they said, and what the row adds of its own.
 * @author SashexSRB
 */

#pragma once

#include "MessageRef.h"

#include <QStyledItemDelegate>

class QTextLayout;

namespace synapsys::ui {

    /** @return When, short: the time today, "Yesterday", else the date; empty for none. */
    QString cardWhen(const QDateTime& sent);

    /** @brief At most @p maxLines lines of @p layout, the last leaving @p ellipsis room when words are left; @return whether they are. */
    bool layOutLines(QTextLayout& layout, int width, int ellipsis, int maxLines = 2);

    /** @brief The card skeleton; the subclass says which message a row is and paints its head's right and its foot. */
    class MessageCardDelegate : public QStyledItemDelegate {
    public:
        /** @brief A head at least @p leastHead high, @p headGap over the words. */
        MessageCardDelegate(int leastHead, int headGap, QObject* parent);

        QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
        void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override;

    protected:
        static constexpr int kPad = 10; ///< Around a card's words; the gutter dot sits in it.

        /** @return The message row @p index shows; null for none. */
        virtual const MessageRef* refAt(const QModelIndex& index) const = 0;

        /** @return The gutter dot's colour for @p index; invalid for none. */
        virtual QColor dotAt(const QModelIndex& index) const { Q_UNUSED(index) return QColor(); }

        /** @brief Paints the head's right end in @p head for @p index; @return how wide it is. */
        virtual int paintTag(QPainter* p, const QRect& head, const QModelIndex& index) const = 0;

        /** @return The room under the words. */
        virtual int footHeight() const { return 0; }

        /** @brief Paints the foot at the bottom of @p area. */
        virtual void paintFoot(QPainter* p, const QRect& area, const QStyleOptionViewItem& option) const {
            Q_UNUSED(p) Q_UNUSED(area) Q_UNUSED(option)
        }

        /** @return The head's height for @p font. */
        int headHeight(const QFont& font) const;

        /** @return @p font a step down, for the head and the foot. */
        static QFont smallOf(const QFont& font);

    private:
        int leastHead_;
        int headGap_;
    };
}
