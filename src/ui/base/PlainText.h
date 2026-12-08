/**
 * @file PlainText.h
 * @brief Showing other people's text as text: in labels, tooltips, buttons and menus.
 * @author SashexSRB
 *
 * A QLabel and a tooltip guess whether their text is markup, and take it as
 * markup as soon as a tag appears in its first line. A role or a server name
 * holding <img src="//host/x"> would then make the client fetch that address
 * (on Windows, over SMB with the user's credentials) or read a local file.
 * A button or a menu entry takes '&' as the mark of a shortcut key instead,
 * so "R&D" shows as "RD" and steals Alt+D. These helpers make each of them
 * show exactly what was sent.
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

    /** @brief A wrapping label showing @p words as they are, named @p objectName for the style. */
    inline QLabel* plainLabel(const QString& words, const char* objectName, QWidget* parent) {
        auto* l = plainLabel(new QLabel(words, parent));
        l->setObjectName(QString::fromLatin1(objectName));
        l->setWordWrap(true);
        return l;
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
