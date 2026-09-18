/**
 * @file ClientSession.h
 * @brief Single owner of all per-login session state.
 * @author SashexSRB
 *
 * Before this existed, session state lived as private members of AppController
 * and was handed out through non-const accessors (`User& currentUser()`), which
 * meant EventController mutated AppController's internals directly. Every
 * controller that needed to know "who am I" or "what channel am I in" therefore
 * needed a pointer to AppController.
 *
 * ClientSession replaces that: it is the one place session state lives, it is
 * read-only from the outside except through explicit setters, and it notifies
 * interested controllers by signal. Controllers depend on ClientSession instead
 * of on each other.
 *
 * The DM ephemeral-message cache, the ephemeral-session-divider-shown set, and
 * the pending-outgoing-DM-mode map also live here (added when the DM cluster
 * was split into DmIdentityController / DmSessionController /
 * DmMessageController / DmConversationController): all three are read and
 * written by more than one of those controllers, and none of them are allowed
 * to hold a pointer to another, so the data has to live somewhere all of them
 * can already reach.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QSet>
#include <functional>

#include "src/model/User.h"
#include "src/model/Message.h"

namespace synapsys::session {

/**
 * @brief Long-lived DM identity key material for the logged-in account.
 *
 * @warning The private key members and @ref ClientSession::dmMasterKey are
 *          plain QByteArray and therefore implicitly shared and not
 *          reliably zeroable. Replacing these with a locked-page SecureBytes
 *          type is a later refactor stage; this struct exists so that when that
 *          happens there is exactly one type to change.
 */
struct DmIdentity {
    QByteArray dhPublicKey;
    QByteArray dhPrivateKey;
    QByteArray signPublicKey;
    QByteArray signPrivateKey;

    bool isValid() const { return !dhPrivateKey.isEmpty() && !signPrivateKey.isEmpty(); }
    void clear();
};

/**
 * @class ClientSession
 * @brief Holds the identity and navigation state of the current login.
 *
 * Lifetime: constructed once by the composition root and outlives every
 * controller. @ref clear is called on logout/disconnect rather than destroying
 * and recreating the object, so existing signal connections stay valid.
 */
class ClientSession : public QObject {
    Q_OBJECT
public:
    explicit ClientSession(QObject* parent = nullptr);

    // --- Authenticated user ---------------------------------------------------

    /** @brief The currently authenticated user. Empty/default when logged out. */
    const model::User& user() const { return user_; }

    /** @brief True once a login has succeeded and @ref setUser has been called. */
    bool isAuthenticated() const { return authenticated_; }

    /** @brief Replaces the current user and emits @ref userChanged. */
    void setUser(const model::User& user);

    // --- Channel navigation ---------------------------------------------------

    /** @brief Id of the selected text channel, or 0 when none is selected. */
    quint64 currentChannelId() const { return currentChannelId_; }

    /** @brief Selects a channel. Emits @ref currentChannelChanged when it differs. */
    void setCurrentChannelId(quint64 channelId);

    // --- DM navigation --------------------------------------------------------

    /** @brief User id of the DM conversation on screen, empty when in a channel. */
    const QString& currentDmPeerId() const { return currentDmPeerId_; }

    /** @brief True when the message view is showing a DM rather than a channel. */
    bool isInDmConversation() const { return !currentDmPeerId_.isEmpty(); }

    /** @brief Switches the DM peer. Emits @ref currentDmPeerChanged when it differs. */
    void setCurrentDmPeerId(const QString& peerUserId);

    // --- DM identity ----------------------------------------------------------

    /** @brief Account id used to key the on-disk DM identity/session/history stores. */
    const QString& dmAccountId() const { return dmAccountId_; }

    /**
     * @brief The account's master key: the root secret every local DM store is
     *        sealed under.
     *
     * Comes from LocalVault::unlock(), not from the password - changing the
     * password re-wraps this key rather than replacing it, which is what keeps
     * the stores readable across a password change.
     */
    const QByteArray& dmMasterKey() const { return dmMasterKey_; }

    /** @brief The unsealed DM identity keys for this session. */
    const DmIdentity& dmIdentity() const { return dmIdentity_; }

    /** @brief True once DM identity has been generated or loaded for this login. */
    bool hasDmIdentity() const { return !dmAccountId_.isEmpty() && dmIdentity_.isValid(); }

    /**
     * @brief Installs the unsealed DM identity for this session.
     * @param accountId  Store key for this account.
     * @param masterKey  The account's master key, from LocalVault::unlock().
     * @param identity   The unsealed key material.
     */
    void setDmIdentity(const QString& accountId,
                       const QByteArray& masterKey,
                       const DmIdentity& identity);

    // --- DM ephemeral conversation state ---------------------------------------
    //
    // Shared by DmMessageController (writes, on send/receive/edit/delete) and
    // DmConversationController (reads, when switching into a conversation, and
    // clears, when a conversation is removed or its history deleted).

    /** @brief All in-memory-only messages cached for @p peerUserId's ephemeral session. */
    QList<model::Message> ephemeralMessages(const QString& peerUserId) const;

    /** @brief Appends a message to @p peerUserId's ephemeral cache. */
    void appendEphemeralMessage(const QString& peerUserId, const model::Message& message);

    /**
     * @brief Mutates the first cached message with matching @p messageId in place.
     *        No-op if the peer has no cache or the id isn't found.
     */
    void updateEphemeralMessage(const QString& peerUserId, const QString& messageId,
                                 const std::function<void(model::Message&)>& mutator);

    /** @brief Drops all cached ephemeral messages for @p peerUserId. */
    void clearEphemeralMessages(const QString& peerUserId);

    /** @brief Whether the "ephemeral session started" divider has already been shown for @p peerUserId. */
    bool ephemeralDividerShown(const QString& peerUserId) const;
    void markEphemeralDividerShown(const QString& peerUserId);
    void clearEphemeralDividerShown(const QString& peerUserId);

    // --- DM pending-outgoing-request mode ---------------------------------------
    //
    // Set by DmSessionController when a request is sent, before the session
    // exists; read by DmConversationController so a conversation opened while a
    // request is still pending shows the right mode/divider ahead of time.

    bool hasPendingOutgoingDmMode(const QString& peerUserId) const;
    bool pendingOutgoingDmMode(const QString& peerUserId) const;
    void setPendingOutgoingDmMode(const QString& peerUserId, bool ephemeral);

    /** @brief Returns and removes the stored mode; false if none was stored. */
    bool takePendingOutgoingDmMode(const QString& peerUserId);
    void clearPendingOutgoingDmMode(const QString& peerUserId);

    // --- Lifecycle ------------------------------------------------------------

    /**
     * @brief Drops all session state and scrubs what can be scrubbed.
     *
     * Emits @ref cleared last, after every field is already reset, so handlers
     * observe a fully logged-out session.
     */
    void clear();

signals:
    void userChanged(const synapsys::model::User& user);
    void currentChannelChanged(quint64 channelId);
    void currentDmPeerChanged(const QString& peerUserId);
    void dmIdentityChanged();
    void cleared();

private:
    model::User user_;
    bool        authenticated_ = false;

    quint64 currentChannelId_ = 0;
    QString currentDmPeerId_;

    QString    dmAccountId_;
    QByteArray dmMasterKey_;
    DmIdentity dmIdentity_;

    QHash<QString, QList<model::Message>> ephemeralMessageCache_;
    QSet<QString> ephemeralDividerShown_;
    QHash<QString, bool> pendingOutgoingDmMode_;
};

} // namespace synapsys::session