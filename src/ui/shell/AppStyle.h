/**
 * @file AppStyle.h
 * @brief The app's own icons where Qt would draw the platform's: message boxes, dialog buttons, clear buttons.
 * @author SashexSRB
 */

#pragma once

#include <QProxyStyle>

namespace synapsys::ui {

    /** @brief Hands out the app's stroke icons (see Icons.h) for Qt's standard ones. */
    class AppStyle : public QProxyStyle {
    public:
        /** @brief Wraps Fusion on every platform: the style sheet is written for it, the native styles ignore parts of it. */
        AppStyle();

        /** @brief Dialog button boxes without icons; the rest as the base style says. */
        int styleHint(StyleHint hint, const QStyleOption* option = nullptr, const QWidget* widget = nullptr,
                      QStyleHintReturn* returnData = nullptr) const override;

        /** @brief The app's icons for message boxes and the clear button; the rest from the base style. */
        QIcon standardIcon(StandardPixmap standardIcon, const QStyleOption* option = nullptr,
                           const QWidget* widget = nullptr) const override;
    };
}
