/**
 * @file RolePill.h
 * @brief One role as a member card shows it, and a divider's heading over a group of them.
 * @author SashexSRB
 *
 * A dot of the role's colour and its name on a chip; the same look painted into list rows.
 */

#pragma once

#include "src/ui/base/widgets/Chip.h"

#include <QColor>
#include <QWidget>

class QPainter;

/** @brief A role as a chip: the dot of its color, then its name; as a widget, or painted into a row. */
class RolePill {
public:
    RolePill() = delete;

    /** @brief The widest a chip grows: a card's width, less its padding. */
    static constexpr int kMaxWidth = 272;

    /** @brief A role's chip: @p name (plain text) after a dot of @p colour (invalid for one of its own), @p note under its tooltip. */
    static synapsys::ui::Chip* chip(const QString& name, const QColor& colour, QWidget* parent, const QString& note = {},
                                    bool clickable = false);

    /** @return What a role chip's X says for @p name. */
    static QString removeTip(const QString& name);

    /**
     * @brief A divider's heading: its name in small capitals, then a line to the edge.
     * @param name The divider's name, shown as plain text.
     * @param parent Parent widget.
     * @return The heading, owned by @p parent.
     */
    static QWidget* dividerHeading(const QString& name, QWidget* parent);

    /**
     * @brief How large a chip without an X is for @p name, so lists and posts can draw one too.
     * @param name The role's name.
     * @param font The font it is written in.
     * @return Its size, at most kMaxWidth wide.
     */
    static QSize chipSize(const QString& name, const QFont& font);

    /**
     * @brief Paints a chip as a member card shows it: the dot of the role's colour and its name.
     * @param painter Where.
     * @param rect The chip's box; the name is cut to fit it.
     * @param name The role's name, drawn as plain text.
     * @param colour The role's colour; invalid for one of its own.
     * @param font The font the name is written in.
     * @param text The text colour of whatever it sits on.
     */
    static void paintChip(QPainter* painter, const QRectF& rect, const QString& name, const QColor& colour,
                          const QFont& font, const QColor& text);

private:
    static constexpr int kDotSize = 10;
};
