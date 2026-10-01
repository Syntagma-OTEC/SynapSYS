/**
 * @file RoundedPopups.h
 * @brief Lets the corners of rounded popups show what is behind them.
 * @author SashexSRB
 *
 * A popup is a window of its own, and a window is a rectangle: the theme
 * rounds the corners of menus, tooltips, dropdown lists and the pickers,
 * but what lies outside the rounding is still the window, painted in its
 * square background. One filter on the application makes each of them
 * translucent as it is first polished, before its window exists, so only
 * the rounded shape the theme draws is seen.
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
         * @return true for menus, tooltips, dropdown lists and the emoji and GIF pickers.
         */
        static bool isRoundedPopup(const QObject* widget);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        explicit RoundedPopups(QObject* parent) : QObject(parent) {}
    };

}
