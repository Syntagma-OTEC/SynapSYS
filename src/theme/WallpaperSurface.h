/**
 * @file WallpaperSurface.h
 * @brief Paints the wallpaper behind one page and lets it show through the panels.
 * @author SashexSRB
 *
 * Works with any theme without knowing its stylesheet: after the theme is
 * applied, every widget on the page that paints the page colour turns clear,
 * and every panel (lists, trees, text boxes) keeps its own colour at the
 * chosen opacity. Buttons, banners, pills and popups are left as the theme
 * made them. Without a wallpaper nothing is touched.
 */

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

class QTimer;
class QWidget;

namespace synapsys::theme {

    /**
     * @class WallpaperSurface
     * @brief The wallpaper on one page.
     */
    class WallpaperSurface : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Attaches to a page and follows the wallpaper and the theme from then on.
         * @param page The page to paint behind.
         * @param parent Qt parent object.
         */
        explicit WallpaperSurface(QWidget* page, QObject* parent = nullptr);

    protected:
        /** @brief Paints the wallpaper under the page, before the page paints itself. */
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        /** @brief Takes every change back, then, with a wallpaper, redoes them for the theme in use. */
        void restyle();

        /** @brief Puts back every widget's own stylesheet. */
        void clearOverrides();

        /** @brief Makes the page's containers clear and its panels see-through. */
        void applyOverrides();

        /** @brief The page. */
        QWidget* page_;

        /** @brief Widgets given an override, to take it back again. */
        QList<QPointer<QWidget>> touched_;

        /** @brief Gathers bursts of changes, such as a slider being dragged, into one restyle. */
        QTimer* pending_;
    };

}
