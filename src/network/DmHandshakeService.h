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

    class DmHandshakeService {
    public:
        struct HandshakeResult {
            QByteArray sessionKey;           // 32 bytes, derived via HKDF
            QByteArray ephemeralPublicKey;   // EK_A public half; must be sent to the responder
        };

        // Verifies a fetched bundle: SPK really belongs to this identity (signed by
        // signPublicKey), and the bundle really came from the pinned TOFU server key.
        // Throws on any failure; caller must not proceed with the handshake if this throws.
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

        /** Initiator side. Call only after verifyBundle() succeeded on the target's bundle. */
        static HandshakeResult initiateHandshake(
            const QByteArray& ownDhPrivateKey,      // our IK_dh private
            const QByteArray& targetDhPublicKey,    // their IK_dh
            const QByteArray& targetSpkPublicKey,
            bool hasOpk,
            const QByteArray& targetOpkPublicKey);

        /**
         * Responder side. ownOpkPrivateKey should be empty if the initiator's message
         * indicates no OPK was used (must match what initiateHandshake did).
         */
        static QByteArray completeAsResponder(
            const QByteArray& ownDhPrivateKey,
            const QByteArray& ownSpkPrivateKey,
            const QByteArray& ownOpkPrivateKey,          // empty if none used
            const QByteArray& initiatorDhPublicKey,
            const QByteArray& initiatorEphemeralPublicKey);

    private:
        /** @brief One X25519 scalar multiplication. @throws on an invalid public key. */
        static QByteArray dh(const QByteArray& privateKey, const QByteArray& publicKey);

        /** @brief Concatenates the DH outputs and runs HKDF-SHA256 to a 32-byte session key. */
        static QByteArray hkdf(const QVector<QByteArray>& dhOutputs);
    };

}
