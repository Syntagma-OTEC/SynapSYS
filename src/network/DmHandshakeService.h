/**
 * @file DmHandshakeService.h
 * @brief X3DH-style handshake: bundle verification and session-key agreement.
 * @author SashexSRB
 *
 * Stateless. verifyBundle() must succeed before either handshake half is
 * called, or the client may be agreeing a key with a server-substituted
 * identity.
 */

#pragma once

#include <QByteArray>
#include <QVector>
#include <QtGlobal>

namespace synapsys::network {

    /**
     * @class DmHandshakeService
     * @brief Verifies prekey bundles and derives the shared secret both sides start from.
     */
    class DmHandshakeService {
    public:
        /**
         * @struct HandshakeResult
         * @brief What the initiator holds once it has run the handshake.
         */
        struct HandshakeResult {
            QByteArray sessionKey;         ///< 32-byte secret, derived via HKDF.
            QByteArray ephemeralPublicKey; ///< EK_A public half; must be sent to the responder.
        };

        /**
         * @brief Checks that a fetched bundle is genuine before it is used.
         *
         * Verifies that the signed prekey belongs to this identity and that the
         * bundle came from the pinned server. Throws so it cannot be ignored.
         *
         * @param serverIdentityPublicKey The pinned server key, from ServerTrustStore.
         * @param userIdBytes The bundle owner's user id, as signed.
         * @param dhPublicKey The owner's X25519 identity key.
         * @param signPublicKey The owner's Ed25519 identity key.
         * @param spkPublicKey The signed prekey's public half.
         * @param spkSignature The owner's signature over the signed prekey.
         * @param spkKeyId The signed prekey's id.
         * @param hasOpk Whether the bundle carries a one-time prekey.
         * @param opkPublicKey The one-time prekey's public half, if any.
         * @param opkKeyId The one-time prekey's id, if any.
         * @param timestampMs When the server assembled the bundle.
         * @param serverSignature The server's signature over the whole bundle.
         * @throws std::runtime_error on any failed check.
         */
        static void verifyBundle(
            const QByteArray& serverIdentityPublicKey,
            const QByteArray& userIdBytes,
            const QByteArray& dhPublicKey,
            const QByteArray& signPublicKey,
            const QByteArray& spkPublicKey,
            const QByteArray& spkSignature,
            qint64 spkKeyId,
            bool hasOpk,
            const QByteArray& opkPublicKey,
            qint64 opkKeyId,
            qint64 timestampMs,
            const QByteArray& serverSignature);

        /**
         * @brief Initiator side. Call only after verifyBundle() succeeded.
         * @param ownDhPrivateKey Our X25519 identity private key.
         * @param targetDhPublicKey The target's X25519 identity key.
         * @param targetSpkPublicKey The target's signed prekey.
         * @param hasOpk Whether a one-time prekey is being used.
         * @param targetOpkPublicKey The target's one-time prekey, if any.
         * @param ephemeral Whether the conversation is asked for with history off.
         *        Bound into the key with both identity keys: a relay that
         *        changes the mode in the request leaves the two sides with
         *        different keys, so nothing it changed is ever read.
         * @return The session key and the ephemeral key to send with it.
         */
        static HandshakeResult initiateHandshake(
            const QByteArray& ownDhPrivateKey,
            const QByteArray& targetDhPublicKey,
            const QByteArray& targetSpkPublicKey,
            bool hasOpk,
            const QByteArray& targetOpkPublicKey,
            bool ephemeral);

        /**
         * @brief Responder side. Recomputes the same secret from our own keys.
         * @param ownDhPrivateKey Our X25519 identity private key.
         * @param ownSpkPrivateKey The private half of the signed prekey the initiator used.
         * @param ownOpkPrivateKey The one-time prekey used, empty if the initiator used none.
         * @param initiatorDhPublicKey The initiator's X25519 identity key.
         * @param initiatorEphemeralPublicKey The initiator's ephemeral key.
         * @param ephemeral The mode the request said; see initiateHandshake().
         * @return The same 32-byte session key the initiator derived, if
         *         both sides were told the same mode.
         */
        static QByteArray completeAsResponder(
            const QByteArray& ownDhPrivateKey,
            const QByteArray& ownSpkPrivateKey,
            const QByteArray& ownOpkPrivateKey,
            const QByteArray& initiatorDhPublicKey,
            const QByteArray& initiatorEphemeralPublicKey,
            bool ephemeral);

    private:
        /**
         * @brief One X25519 scalar multiplication.
         * @param privateKey Our private half.
         * @param publicKey The peer's public half.
         * @return The shared output.
         * @throws std::runtime_error on an invalid public key.
         */
        static QByteArray dh(const QByteArray& privateKey, const QByteArray& publicKey);

        /**
         * @brief Concatenates the DH outputs and runs HKDF-SHA256 over them.
         * @param dhOutputs The outputs, in the order both sides agree on.
         * @param initiatorIdentity The initiator's X25519 identity key.
         * @param responderIdentity The responder's X25519 identity key.
         * @param ephemeral The mode asked for.
         * @return A 32-byte session key, under a domain that names the
         *         version, the mode and both identities.
         */
        static QByteArray hkdf(const QVector<QByteArray>& dhOutputs, const QByteArray& initiatorIdentity,
                               const QByteArray& responderIdentity, bool ephemeral);

        /**
         * @brief The X25519 public key of a private one.
         * @throws std::runtime_error if the key is of the wrong length.
         */
        static QByteArray publicKeyOf(const QByteArray& privateKey);
    };

}
