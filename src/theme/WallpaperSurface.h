/**
 * @file WallpaperSurface.h
 * @brief Paints the wallpaper behind one page and lets it show through the panels.
 * @author SashexSRB
 *
 * Works with any theme without knowing its stylesheet: after the theme is
 * applied, every widget on the page that paints the page colour turns clear,
 * and every panel (lists, trees, text boxes, and any widget that says it is
 * one through kPanelProperty) keeps its own colour at the chosen opacity.
 * Buttons, banners, pills and popups are left as the theme made them.
 * Without a wallpaper nothing is touched.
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
         * @brief Set to true on a widget that is a panel without being a list or a text box.
         *
         * Such as the profile panel under the channels: framed like the lists
         * around it, so it has to let the wallpaper through as they do.
         */
        static constexpr auto kPanelProperty = "wallpaperPanel";


        /**
         * @brief Attaches to a page and follows the wallpaper and the theme from then on.
         * @param page The page to paint behind.
         * @param parent Qt parent object.
         */
        explicit WallpaperSurface(QWidget* page, QObject* parent = nullptr);

        /** @brief Stops watching every widget of the application. */
        ~WallpaperSurface() override;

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

        /**
         * @brief Makes one widget clear, or see-through if it is a panel; leaves it alone otherwise.
         * @param w The widget, in the page.
         * @param pageColour The page's own colour, which clears.
         * @param alpha How opaque a panel stays, 0 to 255.
         */
        void applyOverride(QWidget* w, const QColor& pageColour, int alpha);

        /** @brief Fits the widgets made since the last pass. */
        void fitNewcomers();

        /** @brief Widgets polished since the last pass, waiting to be fitted. */
        QList<QPointer<QWidget>> newcomers_;

        /** @brief The page; it may go first, as the chat page does at quitting. */
        QPointer<QWidget> page_;

        /** @brief Widgets given an override, to take it back again. */
        QList<QPointer<QWidget>> touched_;

        /** @brief Gathers bursts of changes, such as a slider being dragged, into one restyle. */
        QTimer* pending_;

        /** @brief What styledFor_ holds before the first restyle and after a theme change. */
        static constexpr int kNotStyled = -2;

        /** @brief The opacity the overrides were made for; -1 for no wallpaper. */
        int styledFor_ = kNotStyled;
    };

}
