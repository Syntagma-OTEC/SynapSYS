/** @file CardBody.h @brief A poll's or a form's card, in place of the words: its question or title, options or buttons, a line of counts. */
#pragma once

#include "src/ui/chat/kinds/MessageBodyKind.h"

#include <QFont>
#include <QStringList>

class CardBody : public MessageBodyKind {
public:
    static constexpr int kPad = 12;  ///< Inside a card, a reflex's too.

    /** @brief Where everything on a poll's or a form's card is, from its top left corner. */
    struct Geometry {
        int height = 0;
        int width = 0;
        QStringList title;             ///< The question, or the form's title, in lines.
        QStringList description;       ///< A form's description, in lines.
        int titleTop = 0, descriptionTop = 0;
        QVector<QRect> options;        ///< A poll's options.
        QRect footer;                  ///< The line of counts and times.
        QRect fill;                    ///< A form's "Fill in".
        QRect answers;                 ///< A form's "Answers", for those who may read them; null otherwise.
    };

    /** @brief What on a card is at a point on screen. */
    struct Hit { enum Kind { None, Option, Fill, Answers } kind = None; int option = -1; };

    /** @return The card of a message laid out at @p width; height 0 for a message that is not one. */
    static Geometry geometry(const UiMessageDelegate& d, const QModelIndex& index, const QFont& font, int width);

    /** @return What on a card is at @p pos, in a row on screen. */
    static Hit hitAt(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index, const QPoint& pos);

    /** @return @p text broken to @p width, at most @p maxLines, the last cut short with an ellipsis if it goes on. */
    static QStringList wrapped(const QString& text, const QFont& font, int width, int maxLines);

    static QFont titleFont(QFont font);              ///< A card's title: the list's font, bold.
    static QFont metaFont(const QFont& font);        ///< A card's counts and times.

    int height(const UiMessageDelegate& d, const MessageLayout* layout, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const override;
    QVector<QRect> parts(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) const override;
    int partAt(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const override;
    void press(UiMessageDelegate& d, const QStyleOptionViewItem& row, const QModelIndex& index, int part) const override;

private:
    static constexpr int kFill = 1000, kAnswers = 1001;  ///< partAt()'s numbers for a form's buttons; a poll's options are theirs.

    static bool mayReadAnswers(const UiMessageDelegate& d, const QModelIndex& index);  ///< Its author, or a moderator here.
};
