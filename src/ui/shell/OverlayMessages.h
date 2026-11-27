/**
 * @file OverlayMessages.h
 * @brief Notices, yes-or-no questions and short answers in an overlay, instead of a window.
 * @author SashexSRB
 */

#pragma once

#include "Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"

#include <QString>
#include <QStringList>

#include <functional>

class QWidget;

namespace synapsys::ui {

    /** @brief Shows a notice with an OK button. */
    void showNotice(QWidget* over, Notice kind, const QString& title, const QString& body,
                    const OverlayOptions& options = {});

    /** @brief Asks a question to be answered yes or no. */
    void askToConfirm(QWidget* over, const QString& title, const QString& body, std::function<void()> onYes);

    /** @brief Asks for one line of text, as a name. */
    void askForText(QWidget* over, const QString& title, const QString& label, const QString& initial,
                    std::function<void(const QString&)> onOk);

    /** @brief Asks for one choice from a list. */
    void askForItem(QWidget* over, const QString& title, const QString& label, const QStringList& items,
                    std::function<void(int)> onChosen);

}
