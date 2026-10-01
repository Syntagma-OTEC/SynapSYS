/**
 * @file QtUserPrompts.h
 * @brief IUserPrompts shown inside the main window, over what is behind.
 * @author SashexSRB
 */

#pragma once

#include <QCoreApplication>
#include <QPointer>
#include <QWidget>

#include "IUserPrompts.h"

class QMessageBox;

namespace synapsys::ui {

/**
 * @class QtUserPrompts
 * @brief Shows notices and questions as message boxes in an overlay on the main window.
 *
 * A notice is shown and the call returns. A question waits for its answer, as
 * QMessageBox::exec() did, with the same nested event loop: what asks it
 * goes on from the answer exactly as before. Both outlast the login, since
 * what they say often comes as it ends.
 *
 * Holds the window as a QPointer, so a prompt raised while it is being torn
 * down is not shown, and a question answers no, instead of dereferencing a
 * dangling pointer.
 */
class QtUserPrompts final : public IUserPrompts {
    Q_DECLARE_TR_FUNCTIONS(QtUserPrompts)

public:
    /**
     * @brief Builds the prompts, remembering the window to parent them to.
     * @param parent The main window, held weakly.
     */
    explicit QtUserPrompts(QWidget* parent);

    /**
     * @brief Shows a neutral notice.
     * @param title The dialog's title.
     * @param body The text to show.
     */
    void info(const QString& title, const QString& body) override;

    /**
     * @brief Shows a recoverable problem.
     * @param title The dialog's title.
     * @param body The text to show.
     */
    void warn(const QString& title, const QString& body) override;

    /**
     * @brief Shows a serious problem.
     * @param title The dialog's title.
     * @param body The text to show.
     */
    void error(const QString& title, const QString& body) override;

    /**
     * @brief Asks a yes/no question.
     * @param title The dialog's title.
     * @param body The question to ask.
     * @return true only if the user explicitly confirmed.
     */
    bool confirm(const QString& title, const QString& body) override;

    /**
     * @brief Asks whether to pin a server's identity key.
     * @param serverName Server-advertised display name, shown only.
     * @param fingerprint Fingerprint the user is being asked to vouch for.
     * @return true to pin this identity.
     */
    bool confirmNewServerIdentity(const QString& serverName,
                                  const QString& fingerprint) override;

    /**
     * @brief Asks whether to accept an incoming DM request.
     * @param peerDisplayName Requesting user's display name.
     * @param mode Mode the peer asked for.
     * @return true to accept, false to reject.
     */
    bool askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) override;

private:
    /**
     * @brief The window the prompts are shown over.
     * @return The widget, or null if it has already been destroyed.
     */
    QWidget* parent() const { return parent_.data(); }

    /**
     * @brief Shows a notice and returns.
     * @param icon Information, Warning or Critical.
     * @param title Its heading.
     * @param body What it says.
     */
    void notice(int icon, const QString& title, const QString& body);

    /**
     * @brief Shows a question and waits for its answer.
     * @param box The question; deleted with its overlay.
     * @return The button it was answered with, as QMessageBox reports it; 0 when dismissed or not shown.
     */
    int ask(QMessageBox* box);

    /** @brief The main window, held weakly so teardown cannot dangle it. */
    QPointer<QWidget> parent_;
};

} // namespace synapsys::ui
