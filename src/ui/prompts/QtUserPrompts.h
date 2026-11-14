/**
 * @file QtUserPrompts.h
 * @brief IUserPrompts shown inside the main window, over what is behind.
 * @author SashexSRB
 */

#pragma once

#include <QCoreApplication>
#include <QHash>
#include <QPointer>
#include <QWidget>

#include <functional>

#include "IUserPrompts.h"

class QDialog;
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

    /** @return true only if the user chose @p accept; Esc and @p reject are no. */
    bool confirmChoice(const QString& title, const QString& body, const QString& accept, const QString& reject) override;
    bool confirmDanger(const QString& title, const QString& body, const QString& accept, const QString& reject) override;

    /**
     * @brief Asks whether to pin a server's identity key.
     * @param serverName Server-advertised display name, shown only.
     * @param fingerprint Fingerprint the user is being asked to vouch for.
     * @return true to pin this identity.
     */
    bool confirmNewServerIdentity(const QString& serverName,
                                  const QString& fingerprint) override;

    /** @brief Takes down the trust question if one is up; it answers no. */
    void withdrawServerIdentityQuestion() override;

    /**
     * @brief Asks whether to accept an incoming DM request.
     * @param peerDisplayName Requesting user's display name.
     * @param mode Mode the peer asked for.
     * @return true to accept, false to reject.
     */
    bool askAcceptDmRequest(const QString& peerDisplayName) override;

    void withdrawDmRequestQuestion(const QString& peerDisplayName) override;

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
     * @param dialog The question; deleted with its overlay.
     * @param wire Connects whatever reads the answer, given the object to use as
     *        the connections' context: it lives exactly as long as the wait, so
     *        nothing connected through it can outlive the caller's frame.
     * @return What the dialog finished with: the button for a QMessageBox, Accepted
     *         or Rejected otherwise; 0 when dismissed or not shown.
     */
    int ask(QDialog* dialog, const std::function<void(QObject* context)>& wire = {});

    /** @brief The main window, held weakly so teardown cannot dangle it. */
    QPointer<QWidget> parent_;

    /** @brief The trust question while it is up, so it can be withdrawn. */
    QPointer<QDialog> identityQuestion_;

    /** @brief The DM request questions while they are up, by the name each asks about, so they can be withdrawn. */
    QHash<QString, QPointer<QDialog>> dmRequestQuestions_;
};

} // namespace synapsys::ui
