/** @file PostRow.h @brief An announcement post drawn as its card: author, title, cover, its body up to a fold, Got it, reactions and links. */
#pragma once

#include "src/ui/chat/UiMessageDelegate.h"
#include "src/ui/chat/kinds/MessageRowKind.h"

#include <QRect>

class PostRow : public MessageRowKind {
public:
    static constexpr int kFold = 280;  ///< A post's body, shown up to here until opened.

    /** @brief Where everything on a post's card is, in the row. */
    struct Geometry {
        QRect card;              ///< The card itself.
        QRect avatar;            ///< Its author's picture.
        QPoint name;             ///< The start of the author's name, on its baseline.
        QPoint date;             ///< The start of when it was posted, on its baseline.
        QRect title;             ///< Its title; null for none.
        QRect cover;             ///< Its cover; null for none.
        QPoint body;             ///< Where its body starts.
        int bodyHeight = 0;      ///< How much of its body shows, up to its fold.
        QRect footer;            ///< Its reactions and links.
        QRect comments;          ///< "N comments", or "Comment".
        QRect readAll;           ///< "Read all"; null when it is not folded.
        QRect gotIt;             ///< A post that asks: its Got it button; null for any other.
        QRect ackBar;            ///< How many got it, as a bar.
        QRect ackText;           ///< "14 of 40 got it".
        QRect notYet;            ///< "26 haven't", for its author and managers; null for others.
        QRect seeWho;            ///< "See who".
        QRect remind;            ///< "Remind them", or when they were last.
        int reactionsRight = 0;  ///< How far its reactions may run before the links.
        int bottom = 0;          ///< Where its row ends.
    };

    /** @return Whether a row is a post drawn as its card: one that is not deleted, nor a forum thread's opening post. */
    static bool is(const UiMessageDelegate& d, const QModelIndex& index);

    /** @return A post's card in its row, below its bands: inset from the list's sides, a gap above and below. */
    static QRect card(const QRect& row);

    /** @return How wide a post's words run in its card: all of it, or what a cover beside them leaves. */
    static int textWidth(const QRect& row, const QModelIndex& index);

    /** @brief Lays out a post's card in @p row. */
    static Geometry geometry(const UiMessageDelegate& d, const QRect& row, const QModelIndex& index, const QFont& font,
                             const UiMessageDelegate::CachedLayout* layout);

    /** @return Whether a post's body is shown cut short, with "Read all" at its card's foot. */
    static bool folded(const UiMessageDelegate& d, const QModelIndex& index, const UiMessageDelegate::CachedLayout* layout);

    /** @return Where a folded post's "Read all" is, in a row on screen; null when it is not folded. */
    static QRect readAll(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index);

    /** @return What "Remind them" says: itself, or how long ago they were reminded. */
    static QString remindText(const QModelIndex& index);

    int height(const UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override;
    bool click(UiMessageDelegate& d, const QStyleOptionViewItem& option, const QModelIndex& index, const QPoint& pos) const override;

private:
    /** @return Its card laid out in a row's @p body on screen; empty while its words are not laid out. */
    static Geometry onScreen(const UiMessageDelegate& d, const QRect& body, const QModelIndex& index);

    /** @return What a post's comments link says: "Comment", or how many there are. */
    static QString commentsText(const UiMessageDelegate& d, const QModelIndex& index);
};
