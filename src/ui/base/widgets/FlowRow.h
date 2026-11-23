/**
 * @file FlowRow.h
 * @brief A row of buttons or chips that wraps onto more lines, and is as tall as the lines it takes.
 * @author SashexSRB
 *
 * A FlowLayout wraps, but the layouts around it ask it for one line's
 * height only; in a narrow window the lines after the first were drawn over
 * what came next. This row keeps its least height to what its lines need at
 * its width, whenever the width or what it holds changes.
 */

#pragma once

#include <QWidget>

class FlowLayout;

/**
 * @class FlowRow
 * @brief A widget whose FlowLayout's lines all get room.
 */
class FlowRow : public QWidget {
public:
    /**
     * @param parent Parent widget.
     * @param spacing The gap between items, across and down.
     */
    explicit FlowRow(QWidget* parent = nullptr, int spacing = 6);

    /** @brief Adds a widget after the ones already there. */
    void addWidget(QWidget* widget);

    /** @brief How each line sits; see FlowLayout::setLineAlignment(). */
    void setLineAlignment(Qt::Alignment alignment);

protected:
    /** @brief Takes the height the lines need at the new width. */
    void resizeEvent(QResizeEvent* event) override;

    /** @brief Takes it again when an item is shown, hidden, added or taken away. */
    bool event(QEvent* event) override;

private:
    /** @brief Sets the least height to what the lines need now. */
    void fitHeight();

    FlowLayout* flow_ = nullptr;
};
