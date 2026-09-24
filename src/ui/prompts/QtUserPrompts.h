/**
 * @file QtUserPrompts.h
 * @brief QMessageBox-backed implementation of IUserPrompts.
 * @author SashexSRB
 */

#pragma once

#include <QCoreApplication>
#include <QPointer>
#include <QWidget>

#include "IUserPrompts.h"

namespace synapsys::ui {

/**
 * @class QtUserPrompts
 * @brief Shows real modal dialogs parented to the main window.
 *
 * Holds the parent as a QPointer so that a prompt raised while the window is
 * being torn down degrades to a parentless dialog instead of dereferencing a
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
     * @brief Asks which mode an outgoing DM request should use.
     * @param peerDisplayName The peer being messaged.
     * @return The chosen mode, or std::nullopt if the dialog was dismissed.
     */
    std::optional<DmMode> askDmMode(const QString& peerDisplayName) override;

    /**
     * @brief Asks whether to accept an incoming DM request.
     * @param peerDisplayName Requesting user's display name.
     * @param mode Mode the peer asked for.
     * @return true to accept, false to reject.
     */
    bool askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) override;

private:
    /**
     * @brief The window to parent dialogs to.
     * @return The widget, or null if it has already been destroyed.
     */
    QWidget* parent() const { return parent_.data(); }

    /** @brief The main window, held weakly so teardown cannot dangle it. */
    QPointer<QWidget> parent_;
};

} // namespace synapsys::ui
