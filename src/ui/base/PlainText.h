/**
 * @file PlainText.h
 * @brief Showing other people's text as text: in labels, tooltips, buttons and menus.
 * @author SashexSRB
 */

#pragma once

#include <QLabel>
#include <QString>

namespace synapsys::ui {

    /** @brief Makes a label show its text as it is, never as markup. @return The same label, to chain. */
    inline QLabel* plainLabel(QLabel* label) {
        label->setTextFormat(Qt::PlainText);
        return label;
    }

    /** @brief A tooltip that shows text as it is. @return The tooltip, or nothing for no text. */
    inline QString plainToolTip(const QString& text) {
        if (text.isEmpty()) return {};
        return QStringLiteral("<p style=\"white-space:pre-wrap; margin:0\">") + text.toHtmlEscaped() + QStringLiteral("</p>");
    }

    /** @brief Text for a button or a menu entry that shows every '&' it holds. */
    inline QString literalMnemonic(QString text) {
        return text.replace(QLatin1Char('&'), QLatin1String("&&"));
    }

}
