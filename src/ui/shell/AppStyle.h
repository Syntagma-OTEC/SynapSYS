/**
 * @file AppStyle.h
 * @brief The app's own icons where Qt would draw the platform's: message boxes, dialog buttons, clear buttons.
 * @author SashexSRB
 */

#pragma once

#include <QProxyStyle>

namespace synapsys::ui {

    /**
     * @class AppStyle
     * @brief Hands out the app's stroke icons (see Icons.h) for Qt's standard ones.
     *
     * A message box shows a help, info, warning or error icon in the theme's
     * colours; dialog buttons carry words only, as the app's own buttons do;
     * a line edit's clear button is the close icon. Everything else is the
     * platform style's, under the stylesheet as before.
     */
    class AppStyle : public QProxyStyle {
    public:
        /** @brief Wraps the platform's default style. */
        AppStyle();

        /** @brief Dialog button boxes without icons; the rest as the base style says. */
        int styleHint(StyleHint hint, const QStyleOption* option = nullptr, const QWidget* widget = nullptr,
                      QStyleHintReturn* returnData = nullptr) const override;

        /** @brief The app's icons for message boxes and the clear button; the rest from the base style. */
        QIcon standardIcon(StandardPixmap standardIcon, const QStyleOption* option = nullptr,
                           const QWidget* widget = nullptr) const override;
    };
}
