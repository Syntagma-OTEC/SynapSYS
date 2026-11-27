/**
 * @file Style.cpp
 * @brief Implementation of Style.h.
 * @author SashexSRB
 */

#include "Style.h"

#include "src/theme/ThemeColors.h"

#include <QLayout>
#include <QStyle>
#include <QWidget>

namespace synapsys::ui {

QColor token(const char* role) {
    return theme::ThemeColors::instance().color(QLatin1String(role));
}

void repolish(QWidget* widget) {
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
}

void setStyleProperty(QWidget* widget, const char* name, const QVariant& value) {
    if (widget->property(name) == value) return;
    widget->setProperty(name, value);
    repolish(widget);
}

void clearLayout(QLayout* layout) {
    while (QLayoutItem* item = layout->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
}

}
