/**
 * @file OverlayMessages.h
 * @brief Notices, yes-or-no questions and short answers in an overlay, instead of a window.
 * @author SashexSRB
 *
 * The same QMessageBox and QInputDialog as before, shown over the window they
 * concern. None of these waits: a notice is simply shown, and what a question
 * leads to runs when it is answered.
 */

#pragma once

#include <QMessageBox>
#include <QString>

#include <functional>

class QWidget;

namespace synapsys::ui {

    /**
     * @brief Shows a notice with an OK button.
     * @param over Any widget of the window it concerns.
     * @param icon Information, Warning or Critical.
     * @param title Its heading, already translated.
     * @param body What it says, already translated.
     */
    void showNotice(QWidget* over, QMessageBox::Icon icon, const QString& title, const QString& body);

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

}
