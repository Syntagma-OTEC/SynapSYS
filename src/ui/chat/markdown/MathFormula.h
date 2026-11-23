/**
 * @file MathFormula.h
 * @brief LaTeX formulas, laid out and drawn by MicroTeX.
 * @author SashexSRB
 *
 * A ```math block and inline $`...`$ are GitHub's syntax for math; what is
 * inside is LaTeX, and MicroTeX turns it into boxes drawn as paths through
 * QPainter, in Latin Modern Math, whose outlines ship in the resources. No
 * font file is loaded and nothing is fetched.
 *
 * Every formula comes from someone else's message, so the parser is kept on a
 * short lead. MicroTeX keeps macro definitions in one table for the whole
 * process, so anything that defines, redefines or changes something global is
 * refused outright: one message must never change how another renders, or
 * expand itself forever. Anything touching files is refused the same way. A
 * formula is capped in length and nesting, and one that lays out to an absurd
 * size is refused after layout. A refused or broken formula is simply not
 * rendered, and the message shows it as the code it was written as.
 */

#pragma once

#include <QColor>
#include <QPointF>
#include <QSizeF>
#include <QString>

#include <memory>

class QPainter;

namespace MathFormula {

    struct Formula;

    /** @brief A laid-out formula, shareable between the documents that show it. */
    using Handle = std::shared_ptr<const Formula>;

    /** @brief Longest formula rendered, in characters. */
    inline constexpr int kMaxLength = 2000;

    /** @brief Deepest nesting of groups rendered. */
    inline constexpr int kMaxDepth = 24;

    /**
     * @brief Whether a formula may be handed to the parser at all.
     * @param tex The LaTeX, as written.
     * @return false for anything too long, too deep, unbalanced, or using a refused command.
     */
    bool acceptable(const QString& tex);

    /**
     * @brief Lays a formula out.
     * @param tex The LaTeX.
     * @param pixelSize The text size, in pixels, it sits among.
     * @param colour Its colour.
     * @param display Display style, as a block of its own, or text style, inline.
     * @return The formula, or null if it is refused or does not parse.
     */
    Handle render(const QString& tex, qreal pixelSize, const QColor& colour, bool display);

    /** @return The formula's width and full height, in pixels. */
    QSizeF size(const Handle& formula);

    /** @return How far the formula reaches below its baseline, in pixels. */
    qreal descent(const Handle& formula);

    /**
     * @brief Draws a formula.
     * @param painter Where to.
     * @param formula What.
     * @param topLeft The top-left corner of its box.
     */
    void paint(QPainter* painter, const Handle& formula, const QPointF& topLeft);

    /**
     * @brief The formula as an inline SVG element, for a saved conversation.
     * @param formula What.
     * @return The <svg> element, sized in pixels; empty if the formula is null.
     */
    QByteArray toSvg(const Handle& formula);

}
