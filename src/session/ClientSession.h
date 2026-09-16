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
 */

#pragma once

#include <QObject>
#include <QString>
#include <QByteArray>

#include "src/model/User.h"

namespace synapsys::session {

/**
 * @brief Long-lived DM identity key material for the logged-in account.
 *
 * @warning The private key members and @ref ClientSession::dmStoragePassword are
 *          plain QByteArray/QString and therefore implicitly shared and not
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

    /** @brief Password (or password hash) used to unseal the local DM key stores. */
    const QString& dmStoragePassword() const { return dmStoragePassword_; }

    /** @brief The unsealed DM identity keys for this session. */
    const DmIdentity& dmIdentity() const { return dmIdentity_; }

    /** @brief True once DM identity has been generated or loaded for this login. */
    bool hasDmIdentity() const { return !dmAccountId_.isEmpty() && dmIdentity_.isValid(); }

    /**
     * @brief Installs the unsealed DM identity for this session.
     * @param accountId        Store key for this account.
     * @param storagePassword  Secret used to seal/unseal the local stores.
     * @param identity         The unsealed key material.
     */
    void setDmIdentity(const QString& accountId,
                       const QString& storagePassword,
                       const DmIdentity& identity);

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
    QString    dmStoragePassword_;
    DmIdentity dmIdentity_;
};

} // namespace synapsys::session
