/**
 * @file OverlayMessages.h
 * @brief Notices, yes-or-no questions and short answers in an overlay, instead of a window.
 * @author SashexSRB
 *
 * The same QMessageBox and QInputDialog as before, shown over the window they
 * concern. None of these waits: a notice is simply shown, and what a question
 * leads to runs when it is answered. Each belongs to the login by default, and
 * closes with it; a notice the user must see whatever happens next takes
 * Scope::App.
 */

#pragma once

#include "Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"

#include <QString>
#include <QStringList>

#include <functional>

class QWidget;

namespace synapsys::ui {

    /**
     * @brief Shows a notice with an OK button.
     * @param over Any widget of the window it concerns.
     * @param kind What it is, which picks its icon.
     * @param title Its heading, already translated.
     * @param body What it says, already translated.
     * @param options How the overlay behaves; Scope::App for one that has to outlast the login.
     */
    void showNotice(QWidget* over, Notice kind, const QString& title, const QString& body,
                    const OverlayOptions& options = {});

    /**
     * @brief Asks a question to be answered yes or no.
     *
     * No is the default, and Esc or a click beside it answers no too.
     *
     * @param over Any widget of the window it concerns; if it is gone by the
     *        time the answer comes, nothing runs.
     * @param title Its heading, already translated.
     * @param body The question, already translated.
     * @param onYes What to do if the answer is yes.
     */
    void askToConfirm(QWidget* over, const QString& title, const QString& body, std::function<void()> onYes);

    /**
     * @brief Asks for one line of text, as a name.
     *
     * Esc or a click beside it cancels, and nothing runs.
     *
     * @param over Any widget of the window it concerns; if it is gone by the
     *        time the answer comes, nothing runs.
     * @param title Its heading, already translated.
     * @param label What to type, already translated.
     * @param initial The text it starts with.
     * @param onOk What to do with the text, if it is given.
     */
    void askForText(QWidget* over, const QString& title, const QString& label, const QString& initial,
                    std::function<void(const QString&)> onOk);

    /**
     * @brief Asks for one choice from a list.
     *
     * Esc or a click beside it cancels, and nothing runs.
     *
     * @param over Any widget of the window it concerns; if it is gone by the
     *        time the answer comes, nothing runs.
     * @param title Its heading, already translated.
     * @param label What to choose, already translated.
     * @param items The choices, as shown; the first is chosen to begin with.
     * @param onChosen What to do with the choice, by its place in @p items.
     */
    void askForItem(QWidget* over, const QString& title, const QString& label, const QStringList& items,
                    std::function<void(int)> onChosen);

}
