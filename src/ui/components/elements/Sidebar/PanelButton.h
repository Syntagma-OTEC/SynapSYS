/**
 * @file PanelButton.h
 * @brief A small icon button for the sidebar's panels, drawn in the theme's colours.
 * @author SashexSRB
 */

#pragma once

#include <QToolButton>

/**
 * @class PanelButton
 * @brief A flat button showing one SVG glyph, muted, and in another colour while pointed at.
 *
 * The icons ship in a neutral grey; this repaints them from the theme, and
 * again whenever the theme changes.
 */
class PanelButton : public QToolButton {
    Q_OBJECT
public:
    /**
     * @brief Builds the button.
     * @param svg The glyph, as a resource path.
     * @param hoverRole The palette role to draw it in while pointed at, as "danger".
     * @param parent Parent widget.
     */
    PanelButton(const QString& svg, const QString& hoverRole, QWidget* parent);

    /** @brief A count in a red pill over the glyph's top right; 0 for none. */
    void setBadge(int count);

    int badge() const { return badge_; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    /** @brief See setBadge(). */
    int badge_ = 0;

    /** @brief Draws the glyph in the theme's colours. */
    void refreshIcon();

    /** @brief The glyph. */
    QString svg_;

    /** @brief The palette role while pointed at. */
    QString hoverRole_;
};
