/**
 * @file IUserPrompts.h
 * @brief Abstraction over blocking user prompts (message boxes, confirmations).
 * @author SashexSRB
 *
 * Controllers depend on this rather than on QMessageBox, so every path that can
 * prompt, including the DM handshake and the trust decision, can be exercised
 * without a display server. Production wires @ref synapsys::ui::QtUserPrompts;
 * tests wire @ref synapsys::ui::FakeUserPrompts and script the answers.
 *
 * All methods block and must be called from the GUI thread. A std::nullopt
 * result means the user dismissed the prompt, which is deliberately distinct
 * from choosing "no".
 */

#pragma once

#include <QString>
#include <optional>

namespace synapsys::ui {

/** @brief Which secrecy mode a DM conversation should run in. */
enum class DmMode {
    Normal,     ///< Messages are persisted to local history.
    Ephemeral   ///< Messages live only in memory for the duration of the session.
};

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
     * @brief Asks which mode to use when starting an outgoing DM request.
     * @param peerDisplayName The peer being messaged.
     * @return The chosen mode, or std::nullopt if the user dismissed the prompt,
     *         in which case no request must be sent.
     */
    virtual std::optional<DmMode> askDmMode(const QString& peerDisplayName) = 0;

    /**
     * @brief Asks whether to accept an incoming DM request.
     * @param peerDisplayName Requesting user's display name.
     * @param mode Mode the peer asked for.
     * @return true to accept, false to reject. Dismissing rejects.
     */
    virtual bool askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) = 0;
};

} // namespace synapsys::ui
