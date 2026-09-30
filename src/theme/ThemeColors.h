/**
 * @file ThemeColors.h
 * @brief The colours of the theme in use, for whatever is painted by hand.
 * @author SashexSRB
 *
 * The stylesheet colours every widget; a delegate or a custom paint has no
 * stylesheet to read. This holds the same palette the stylesheet was made
 * from, role by role, so hand-painted surfaces use the theme's own hover,
 * border and panel colours instead of guessing them from alpha blends.
 */

#pragma once

#include <QColor>
#include <QHash>
#include <QObject>
#include <QString>

namespace synapsys::theme {

    /**
     * @class ThemeColors
     * @brief The palette of the theme in use; ThemeManager fills it on every switch.
     */
    class ThemeColors : public QObject {
        Q_OBJECT
    public:
        /** @return The one instance. */
        static ThemeColors& instance();

        /**
         * @brief One role's colour.
         * @param role A palette role, as the palette files name it ("hover-surface").
         * @return Its colour; the dark default for a role that is not there.
         */
        QColor color(const QString& role) const;

        /**
         * @brief A surface's colour, as see-through as the panels currently are.
         *
         * Surfaces sit on panels, and panels sit on the wallpaper when there
         * is one: this is what a hand-painted surface should use so it stays
         * in step with them.
         *
         * @param role A palette role.
         * @return The colour, its alpha scaled by surfaceOpacity().
         */
        QColor surface(const QString& role) const;

        /** @return How opaque panels are, from 0 to 1; 1 without a wallpaper. */
        qreal surfaceOpacity() const { return surfaceOpacity_; }

        /**
         * @brief Replaces the palette and tells everyone.
         * @param palette Role to #RRGGBB or #AARRGGBB, already validated.
         */
        void setPalette(const QHash<QString, QString>& palette);

        /**
         * @brief Sets how opaque panels are, and tells everyone.
         * @param opacity From 0 to 1.
         */
        void setSurfaceOpacity(qreal opacity);

    signals:
        /** @brief The palette, or the panels' opacity, changed. */
        void changed();

    private:
        ThemeColors() = default;

        /** @brief Role to colour. */
        QHash<QString, QColor> colors_;

        /** @brief See surfaceOpacity(). */
        qreal surfaceOpacity_ = 1.0;
    };

}
