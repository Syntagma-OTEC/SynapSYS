/** @file ReflexBody.h @brief A reflex's post: its words, then its card, a dropdown of roles, its buttons and who decided. */
#pragma once

#include "src/ui/chat/kinds/MessageBodyKind.h"

#include <QFont>
#include <QStringList>

class ReflexBody : public MessageBodyKind {
public:
    /** @brief A reflex's card, dropdown and buttons, laid out from where they start: where each is, and what it says. */
    struct Geometry {
        int height = 0;
        QVector<QRect> buttons;
        QVector<bool> enabled;
        QRect menu;                 ///< A dropdown of roles, above the buttons; null for none.
        bool menuEnabled = false;   ///< Whether this account may pick from it.

        /** @brief One line of the card's words, where it goes in the card. */
        struct Line {
            QPoint  at;
            QString text;
            int     font = 0;       ///< 0 the list's, 1 the card's title's, 2 the card's small one.
            QString colour;         ///< The theme's name for its colour.
        };
        int boxWidth = 0;           ///< The card; 0 for none.
        int boxHeight = 0;
        QVector<Line> lines;
        QRect bar;                  ///< A bar for a number out of another; null for none.
        double share = 0;           ///< How much of it is filled.
        QString tone;               ///< The card's colour, as the reflex named it.
        QString menuText;           ///< What the dropdown says, cut to fit.
        bool menuPicked = false;    ///< Whether that is what this account holds, rather than what it says before.
        QString menuOnly;           ///< Who the dropdown is for, under it, when not for this account; cut to fit.
        int decidedTop = 0;         ///< Where the decision's lines start.
        QStringList decided;        ///< Who decided and how, where the buttons were.
        QStringList labels;         ///< Each button's label, cut to fit.
        QStringList styles;         ///< Each button's style.
        QString buttonsOnly;        ///< Who the buttons are for, under them, when not for this account; cut to fit.
        int buttonsBottom = 0;      ///< Where the buttons end.
    };

    /** @brief Lays out a reflex's card, dropdown, buttons and decision under its words, at @p width. */
    static Geometry geometry(const UiMessageDelegate& d, const QModelIndex& index, const QFont& font, int width);

    int height(const UiMessageDelegate& d, const MessageLayout* layout, const QModelIndex& index) const override;
    void paint(const UiMessageDelegate& d, QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index, MessageLayout* layout) const override;
    QVector<QRect> parts(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index) const override;
    int partAt(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index, const QPoint& pos) const override;
    void press(UiMessageDelegate& d, const QStyleOptionViewItem& row, const QModelIndex& index, int part) const override;

private:
    static constexpr int kMenu = 1000;  ///< partAt()'s number for the dropdown; the buttons are theirs.

    static void draw(QPainter* painter, const Geometry& g, const QFont& font, int width, const QPoint& at, const QPoint& hover, bool open);  ///< Paints it as geometry() laid it out.

    static const Geometry* measured(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index);  ///< As laid out at the row's width; null when it has not been.

    static int top(const MessageLayout* layout, const QModelIndex& index);  ///< Where it starts below its words.

    static QPoint origin(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index);  ///< Where it starts on screen.


    static QRect menuOnScreen(const UiMessageDelegate& d, const QRect& itemRect, const QModelIndex& index);  ///< The dropdown on screen when this account may pick from it; else null.
};
