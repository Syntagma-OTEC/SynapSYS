/**
 * @file RoundedPopups.h
 * @brief Lets the corners of rounded popups show what is behind them.
 * @author SashexSRB
 *
 * A popup is a window of its own, and a window is a rectangle: the theme
 * rounds the corners of menus, tooltips and dropdown lists, but what lies
 * outside the rounding is still the window, painted in its square
 * background. Qt makes these popups itself, so one filter on the
 * application makes each of them translucent as it is first polished,
 * which for these is before their window exists, and only the rounded
 * shape the theme draws is seen. The emoji and GIF pickers ask for it
 * themselves, since a widget can be shown before it is polished.
 */

#pragma once

#include <QObject>

namespace synapsys::ui {

    /**
     * @class RoundedPopups
     * @brief Application event filter that makes rounded popups translucent.
     */
    class RoundedPopups : public QObject {
    public:
        /**
         * @brief Installs one filter on the application.
         * @param app The application, which also owns the filter.
         */
        static void install(QObject* app);

        /**
         * @brief Whether a widget is one of the popups the theme rounds.
         * @param widget Any widget.
         * @return true for menus, tooltips and dropdown lists.
         */
        static bool isRoundedPopup(const QObject* widget);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        explicit RoundedPopups(QObject* parent) : QObject(parent) {}
    };

}
