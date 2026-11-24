/**
 * @file IUserPrompts.h
 * @brief Abstraction over user prompts (notices, confirmations).
 * @author SashexSRB
 *
 * Controllers depend on this rather than on QMessageBox, so every path that can
 * prompt, including the DM handshake and the trust decision, can be exercised
 * without a display server. Production wires @ref synapsys::ui::QtUserPrompts;
 * a test can wire its own implementation and script the answers.
 *
 * Every method must be called from the GUI thread. Notices return at once;
 * decisions wait for the answer, and dismissing one answers no.
 */

#pragma once

#include <QString>

namespace synapsys::ui {

enum class Notice { Info, Warning, Error }; ///< What a notice is: info(), warn() and error() below, showNotice() for views.

/**
 * @class IUserPrompts
 * @brief Every question the controllers can ask the user.
 */
class IUserPrompts {
public:
    /** @brief Virtual, because implementations are owned through this type. */
    virtual ~IUserPrompts() = default;

    /** @brief Default-constructible by implementations. */
    IUserPrompts() = default;

    /** @brief Not copyable: an implementation owns a parent widget. */
    IUserPrompts(const IUserPrompts&) = delete;

    /** @brief Not copy-assignable, for the same reason. */
    IUserPrompts& operator=(const IUserPrompts&) = delete;

    // --- Notifications --------------------------------------------------------

    /**
     * @brief Neutral notice. Nothing went wrong.
     * @param title The dialog's title.
     * @param body The text to show.
     */
    virtual void info(const QString& title, const QString& body) = 0;

    /**
     * @brief Recoverable problem: bad input, request refused, transient failure.
     * @param title The dialog's title.
     * @param body The text to show.
     */
    virtual void warn(const QString& title, const QString& body) = 0;

    /**
     * @brief Serious problem the user must not miss, such as an identity change.
     * @param title The dialog's title.
     * @param body The text to show.
     */
    virtual void error(const QString& title, const QString& body) = 0;

    // --- Decisions ------------------------------------------------------------

    /**
     * @brief Generic yes/no confirmation.
     * @param title The dialog's title.
     * @param body The question to ask.
     * @return true only if the user explicitly confirmed; dismissing is false.
     */
    virtual bool confirm(const QString& title, const QString& body) = 0;

    /**
     * @brief A confirmation whose two answers say what they do.
     * @param accept What going ahead is called: "Leave and switch".
     * @param reject What staying is called: "Stay". The default answer.
     * @return true only if the user chose @p accept.
     */
    virtual bool confirmChoice(const QString& title, const QString& body, const QString& accept, const QString& reject) {
        Q_UNUSED(accept);
        Q_UNUSED(reject);
        return confirm(title, body);
    }

    /**
     * @brief A confirmation whose yes undoes something (17g-3b): the yes in the danger style, the safe answer in the
     *        neutral one, and the safe answer the default.
     * @return true only if the user explicitly chose @p accept.
     */
    virtual bool confirmDanger(const QString& title, const QString& body, const QString& accept, const QString& reject) {
        return confirmChoice(title, body, accept, reject);
    }

    /**
     * @brief Trust-on-first-use decision for a server we have not seen before.
     *
     * Named rather than folded into @ref confirm because it is a security
     * decision, so a fake can never answer it through a generic default.
     *
     * @param serverName Server-advertised display name, untrusted and shown only.
     * @param fingerprint Fingerprint the user is being asked to vouch for.
     * @return true to pin this identity.
     */
    virtual bool confirmNewServerIdentity(const QString& serverName,
                                          const QString& fingerprint) = 0;

    /**
     * @brief Takes down a trust question still waiting, which then answers no.
     *
     * For when the connection that asked has ended: an answer could no
     * longer pin anything. Does nothing when no such question is up.
     */
    virtual void withdrawServerIdentityQuestion() {}

    /**
     * @brief Asks whether to accept an incoming DM request.
     * @param peerDisplayName Requesting user's display name.
     * @return true to accept, false to reject. Dismissing rejects.
     */
    virtual bool askAcceptDmRequest(const QString& peerDisplayName) = 0;

    /**
     * @brief Takes down a DM request question still waiting, which then answers no.
     *
     * For a request answered on another of one's devices meanwhile: the
     * caller tells that from a real no itself. Does nothing when no such
     * question is up.
     * @param peerDisplayName The name the question was asked with.
     */
    virtual void withdrawDmRequestQuestion(const QString& peerDisplayName) { Q_UNUSED(peerDisplayName) }
};

} // namespace synapsys::ui
