/**
 * @file Style.h
 * @brief Theme colours by name, and the style sheet applied again after a property it reads changes.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QVariant>

class QWidget;

namespace synapsys::ui {

    /** @brief The theme's colour for @p role, as "accent". */
    QColor token(const char* role);

    /** @brief Applies the style sheet to @p widget again, after a property its rules read changed. */
    void repolish(QWidget* widget);

    /** @brief Sets a property the style sheet reads and repolishes, only when the value changes. */
    void setStyleProperty(QWidget* widget, const char* name, const QVariant& value);
}
