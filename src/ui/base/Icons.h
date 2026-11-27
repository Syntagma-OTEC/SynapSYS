/**
 * @file Icons.h
 * @brief The app's icons: one stroke style, drawn from assets/icons, recoloured to the theme.
 * @author SashexSRB
 */

#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>
#include <QStringView>

namespace synapsys::ui {

    /** @brief How a themed icon is coloured when it is not under the pointer. */
    enum class IconTone {
        Normal, ///< Muted, like the rest of the theme's icons.
        Danger  ///< The theme's danger colour, for something that destroys.
    };

    /** @brief Where an icon is among the resources. @p name: Its name, lower case letters, digits and dashes, with at most one folder. */
    QString iconPath(QStringView name);

    /** @return Whether an icon of that name exists. */
    bool hasIcon(QStringView name);

    /** @brief An icon painted in one colour, cached per name, size and colour. @return The pixmap; transparent for an unknown name. */
    QPixmap iconPixmap(QStringView name, int size, const QColor& colour, qreal ratio);

    /** @brief The one SVG tint: @p resource in @p colour, cached; ratio 0 is the app's, bleed crops the file's margin. */
    QPixmap tintedIcon(const QString& resource, int size, const QColor& colour, qreal ratio = 0, qreal bleed = 0);

    /**
     * @brief An icon that follows the theme: muted, the selected text colour under the pointer, dimmed when disabled.
     *
     * The colour is looked up whenever it is painted, so a theme change
     * reaches what is already on screen.
     *
     * @param name Its name; see iconPath().
     * @param tone How it is coloured otherwise.
     * @return The icon; a null one for an unknown name.
     */
    QIcon themedIcon(QStringView name, IconTone tone = IconTone::Normal);

    /** @brief An icon always in one colour of the theme, as a message box's warning in amber. */
    QIcon tintedIcon(QStringView name, const QString& role);
}
