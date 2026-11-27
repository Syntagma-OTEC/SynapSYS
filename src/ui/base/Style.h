/**
 * @file Style.h
 * @brief Theme colours by name, the style sheet applied again after a property it reads changes, a layout emptied.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QVariant>

class QLayout;
class QWidget;

namespace synapsys::ui {

    /** @brief The theme's colour for @p role, as "accent". */
    QColor token(const char* role);

    /** @brief Applies the style sheet to @p widget again, after a property its rules read changed. */
    void repolish(QWidget* widget);

    /** @brief Sets a property the style sheet reads and repolishes, only when the value changes. */
    void setStyleProperty(QWidget* widget, const char* name, const QVariant& value);

    /** @brief Empties @p layout: its widgets hidden at once and deleted later, its items deleted. */
    void clearLayout(QLayout* layout);
}
