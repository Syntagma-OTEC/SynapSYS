/**
 * @file PanelButton.h
 * @brief A small icon button for the sidebar's panels, drawn in the theme's colours.
 * @author SashexSRB
 */

#pragma once

#include <QToolButton>

/**
 * @brief A flat button showing one SVG glyph, muted, and in another colour while pointed at.
 *
 * The icons ship in a neutral grey; this repaints them from the theme, and
 * again whenever the theme changes.
 */
class PanelButton : public QToolButton {
    Q_OBJECT
public:
    /** @brief Builds the button. */
    PanelButton(const QString& svg, const QString& hoverRole, QWidget* parent);

    /** @brief A count in a red pill over the glyph's top right; 0 for none. */
    void setBadge(int count);

    /** @brief Another glyph, or the same in another colour at rest: a mute button that turned red. */
    void setGlyph(const QString& svg, const QString& restRole = QStringLiteral("text-muted"));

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

    /** @brief Its colour at rest; see setGlyph(). */
    QString restRole_ = QStringLiteral("text-muted");

    /** @brief The palette role while pointed at. */
    QString hoverRole_;
};
