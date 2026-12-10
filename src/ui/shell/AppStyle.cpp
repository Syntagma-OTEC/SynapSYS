/**
 * @file AppStyle.cpp
 * @brief Implementation of AppStyle.h.
 * @author SashexSRB
 */

#include "AppStyle.h"

#include "src/ui/base/Icons.h"
#include "src/theme/ThemeColors.h"

namespace synapsys::ui {

AppStyle::AppStyle()
    : QProxyStyle(QStringLiteral("Fusion"))
{
}

int AppStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* returnData) const {
    if (hint == SH_DialogButtonBox_ButtonsHaveIcons) return 0;
    return QProxyStyle::styleHint(hint, option, widget, returnData);
}

QIcon AppStyle::standardIcon(StandardPixmap standardIcon, const QStyleOption* option, const QWidget* widget) const {
    switch (standardIcon) {
        case SP_MessageBoxQuestion:    return tintedIcon(u"help", QStringLiteral("text-muted"));
        case SP_MessageBoxInformation: return tintedIcon(u"info", QStringLiteral("text-muted"));
        case SP_MessageBoxWarning:     return tintedIcon(u"warning", QStringLiteral("status-idle"));
        case SP_MessageBoxCritical:    return tintedIcon(u"error", QStringLiteral("danger"));
        case SP_LineEditClearButton:   return themedIcon(u"close");
        case SP_MediaPlay:             return themedIcon(u"play");
        case SP_MediaPause:            return themedIcon(u"pause");
        default:                       break;
    }
    return QProxyStyle::standardIcon(standardIcon, option, widget);
}

}
