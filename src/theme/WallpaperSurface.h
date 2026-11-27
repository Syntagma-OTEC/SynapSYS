/**
 * @file WallpaperSurface.h
 * @brief Paints the wallpaper behind one page and lets it show through the panels.
 * @author SashexSRB
 */

#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

class QTimer;
class QWidget;

namespace synapsys::theme {

    /** @brief The wallpaper on one page. */
    class WallpaperSurface : public QObject {
        Q_OBJECT
    public:
        /** @brief Set to true on a widget that is a panel without being a list or a text box. */
        static constexpr auto kPanelProperty = "wallpaperPanel";


        /** @brief Attaches to a page and follows the wallpaper and the theme from then on. */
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

        /** @brief Makes one widget clear, or see-through if it is a panel; leaves it alone otherwise. */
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
