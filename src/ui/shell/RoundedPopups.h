/**
 * @file RoundedPopups.h
 * @brief Lets the corners of rounded popups show what is behind them.
 * @author SashexSRB
 */

#pragma once

#include <QObject>

namespace synapsys::ui {

    /** @brief Application event filter that makes rounded popups translucent. */
    class RoundedPopups : public QObject {
    public:
        /** @brief Installs one filter on the application. */
        static void install(QObject* app);

        /** @brief Whether a widget is one of the popups the theme rounds. @return true for menus, tooltips and dropdown lists. */
        static bool isRoundedPopup(const QObject* widget);

    protected:
        bool eventFilter(QObject* watched, QEvent* event) override;

    private:
        explicit RoundedPopups(QObject* parent) : QObject(parent) {}
    };

}
