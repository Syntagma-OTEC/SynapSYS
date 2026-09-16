/**
 * @file DmIdentityController.h
 * @brief Owns DM identity/prekey provisioning: extracted from AppController.
 * @author SashexSRB
 *
 * Split out of AppController's DM cluster. This is the first of four —
 * DmSessionController, DmMessageController, DmConversationController — none
 * of which hold a pointer to each other or to AppController. They talk
 * through signals, wired together by AppController (the composition root),
 * and share state only via ClientSession.
 *
 * Responsibility: after a successful login/register, generate or load this
 * account's long-lived DM identity keypair and prekey bundle, upload the
 * public halves to the server, and keep the one-time-prekey supply topped up
 * as the server reports it running low. Nothing here knows about handshakes,
 * conversations, or message content — see DmSessionController /
 * DmMessageController for those.
 */

#pragma once

#include <QObject>
#include <QString>

#include "src/network/PrekeyService.h"

namespace synapsys::session { class ClientSession; }

namespace synapsys::network {
    class SocketManager;
}

namespace synapsys::controller {

class MessageController;

/**
 * @class DmIdentityController
 * @brief Generates/loads DM identity + prekeys and keeps the prekey supply healthy.
 */
class DmIdentityController : public QObject {
    Q_OBJECT
public:
    explicit DmIdentityController(
        session::ClientSession* session,
        MessageController*      messageController,
        network::SocketManager* socketManager,
        QObject*                parent = nullptr
    );

    /** @brief Connects to MessageController's DM-identity-relevant signals. Call once. */
    void connectSignals();

public slots:
    /**
     * @brief Generates or loads this account's DM identity and provisions prekeys.
     *
     * @param accountId         Store key for this account's local identity/prekey files.
     * @param plaintextPassword Password as typed at login/register — the caller
     *                          is responsible for scrubbing its own copy after
     *                          this call returns; this method takes a copy and
     *                          scrubs that copy before returning.
     * @param isNewAccount      True for a fresh registration, where the password
     *                          itself seals the new identity; false for login,
     *                          where the *hash* (matching what was already used
     *                          to seal the existing identity) is used instead.
     */
    void ensureDmIdentity(const QString& accountId, QString plaintextPassword, bool isNewAccount);

    /**
     * @brief Private key for the signed prekey matching @p spkKeyId.
     *
     * Checks both the current and the previous (mid-rotation) signed prekey,
     * since a peer may have fetched a bundle just before rotation.
     *
     * @return The private key, or an empty QByteArray if @p spkKeyId matches
     *         neither — meaning the request is stale or forged.
     */
    QByteArray signedPrekeyPrivateKey(qint64 spkKeyId) const;

    /**
     * @brief Private key for the one-time prekey @p opkKeyId, without consuming it.
     * @return The private key, or an empty QByteArray if not found (already
     *         consumed by a concurrent request, or unknown).
     */
    QByteArray oneTimePrekeyPrivateKey(qint64 opkKeyId) const;

    /**
     * @brief Removes the one-time prekey @p opkKeyId from the bundle and persists
     *        the change to disk so it cannot be reused by a second handshake.
     *
     * Call only after a handshake using this OPK has actually succeeded.
     */
    void consumeOneTimePrekey(qint64 opkKeyId);

    /**
     * @brief Scrubs and drops the in-memory prekey bundle. Call on logout/disconnect.
     *
     * Does not touch the on-disk store — the bundle is reloaded from there on
     * the next @ref ensureDmIdentity for this account.
     */
    void clearLocalPrekeys();

signals:
    /** @brief Emitted once identity + prekeys are provisioned and uploaded. */
    void identityReady();

    /** @brief Emitted if identity/prekey setup throws. The session is left without DM identity. */
    void identityFailed(const QString& error);

private:
    session::ClientSession* session_;
    MessageController*      messageController_;
    network::SocketManager* socketManager_;

    network::PrekeyService::PrekeyBundle prekeyBundle_;

    void ensurePrekeys(const QString& accountId, const QString& password, bool isFirstTimeIdentity);
    void onPrekeyCountReceived(int count);
};

} // namespace synapsys::controller
