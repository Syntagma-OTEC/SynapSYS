/**
 * @file IUserPrompts.h
 * @brief Abstraction over blocking user prompts (message boxes, confirmations).
 * @author SashexSRB
 *
 * Controllers used to call QMessageBox::* directly, which made every code path
 * that could prompt — including the DM handshake and the TOFU trust decision —
 * impossible to exercise without a display server. Controllers now depend on
 * this interface instead.
 *
 * Production wires @ref synapsys::ui::QtUserPrompts. Tests wire
 * @ref synapsys::ui::FakeUserPrompts and script the answers.
 *
 * All methods are blocking and must be called from the GUI thread. Methods that
 * return std::optional use std::nullopt for "the user dismissed the prompt
 * without choosing", which is deliberately distinct from choosing "no".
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

class IUserPrompts {
public:
    virtual ~IUserPrompts() = default;

    IUserPrompts() = default;
    IUserPrompts(const IUserPrompts&) = delete;
    IUserPrompts& operator=(const IUserPrompts&) = delete;

    // --- Notifications --------------------------------------------------------

    /** @brief Neutral notice. Nothing went wrong. */
    virtual void info(const QString& title, const QString& body) = 0;

    /** @brief Recoverable problem: bad input, request refused, transient failure. */
    virtual void warn(const QString& title, const QString& body) = 0;

    /** @brief Serious problem the user must not miss, e.g. server identity changed. */
    virtual void error(const QString& title, const QString& body) = 0;

    // --- Decisions ------------------------------------------------------------

    /**
     * @brief Generic yes/no confirmation.
     * @return true only if the user explicitly confirmed. Dismissing is false.
     */
    virtual bool confirm(const QString& title, const QString& body) = 0;

    /**
     * @brief Trust-on-first-use decision for a server we have not seen before.
     *
     * Named rather than folded into @ref confirm because it is a security
     * decision: tests must be able to assert on it specifically, and a fake must
     * never answer it by accident via a generic default.
     *
     * @param serverName  Server-advertised display name — untrusted, shown only.
     * @param fingerprint Fingerprint the user is being asked to vouch for.
     * @return true to pin this identity.
     */
    virtual bool confirmNewServerIdentity(const QString& serverName,
                                          const QString& fingerprint) = 0;

    /**
     * @brief Asks which mode to use when starting an outgoing DM request.
     * @return The chosen mode, or std::nullopt if the user dismissed the prompt,
     *         in which case no request must be sent.
     */
    virtual std::optional<DmMode> askDmMode(const QString& peerDisplayName) = 0;

    /**
     * @brief Asks whether to accept an incoming DM request.
     * @param peerDisplayName Requesting user's display name.
     * @param mode            Mode the peer asked for.
     * @return true to accept; false to reject. Dismissing rejects.
     */
    virtual bool askAcceptDmRequest(const QString& peerDisplayName, DmMode mode) = 0;
};

} // namespace synapsys::ui
