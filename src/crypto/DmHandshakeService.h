/**
 * @file DmHandshakeService.h
 * @brief X3DH-style handshake: bundle verification and session-key agreement.
 * @author SashexSRB
 *
 * Stateless. verifyBundle() must succeed before either handshake half is
 * called, or the client may be agreeing a key with a server-substituted
 * identity. Since protocol 54 a handshake is between two devices: both device
 * ids are bound into the key (X3DH info v3).
 */

#pragma once

#include "DeviceList.h"
#include "src/shared/SecureProtocol.h"

#include <QByteArray>
#include <QList>
#include <QString>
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
         * @struct VerifiedBundle
         * @brief A person's bundle once every signature in it checked out.
         */
        struct VerifiedBundle {
            DeviceList list;                ///< Their device list, signed by signPublicKey.
            QList<DmDeviceBundle> devices;  ///< One part per listed device that has a signed prekey, sorted by id.

            /** @return The part for @p deviceId, or nullptr when that device has none. */
            const DmDeviceBundle* find(const QString& deviceId) const;
        };

        /**
         * @brief Checks that a fetched bundle (protocol 54) is genuine before it is used.
         *
         * Verifies, in order: key and id shapes; that the device parts are
         * sorted by device id, unique, each on the list, and no more than it
         * has; the server's signature over dmBundleTranscript() (the bundle
         * came from the pinned server, as it is); the list's signature by
         * @p signPublicKey over deviceListMessage(); and each signed prekey's
         * signature by @p signPublicKey over signedPrekeyMessage() for its
         * device. Throws so it cannot be ignored.
         *
         * Whether @p dhPublicKey and @p signPublicKey are the person's pinned
         * keys is DmPeerIdentityStore::check()'s to say; whether the list is
         * not older than the last one seen is DeviceList::remember()'s.
         *
         * @param serverIdentityPublicKey The pinned server key, from ServerTrustStore.
         * @param userIdBytes The bundle owner's user id, as signed.
         * @param dhPublicKey The owner's X25519 identity key.
         * @param signPublicKey The owner's Ed25519 identity key.
         * @param list The owner's device list, with its signature.
         * @param devices Each device's part, as received.
         * @param timestampMs When the server assembled the bundle.
         * @param serverSignature The server's signature over the whole bundle.
         * @return The verified list and parts.
         * @throws std::runtime_error on any failed check.
         */
        static VerifiedBundle verifyBundle(
            const QByteArray& serverIdentityPublicKey,
            const QByteArray& userIdBytes,
            const QByteArray& dhPublicKey,
            const QByteArray& signPublicKey,
            const DeviceList& list,
            const QList<DmDeviceBundle>& devices,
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
         * @param ownDeviceId This device, bound into the key.
         * @param targetDeviceId The device whose bundle part is used, bound into the key.
         * @return The session key and the ephemeral key to send with it.
         * @throws std::runtime_error on a key of the wrong length or a malformed device id.
         */
        static HandshakeResult initiateHandshake(
            const QByteArray& ownDhPrivateKey,
            const QByteArray& targetDhPublicKey,
            const QByteArray& targetSpkPublicKey,
            bool hasOpk,
            const QByteArray& targetOpkPublicKey,
            bool ephemeral,
            const QString& ownDeviceId,
            const QString& targetDeviceId);

        /**
         * @brief Responder side. Recomputes the same secret from our own keys.
         * @param ownDhPrivateKey Our X25519 identity private key.
         * @param ownSpkPrivateKey The private half of the signed prekey the initiator used.
         * @param ownOpkPrivateKey The one-time prekey used, empty if the initiator used none.
         * @param initiatorDhPublicKey The initiator's X25519 identity key.
         * @param initiatorEphemeralPublicKey The initiator's ephemeral key.
         * @param ephemeral The mode the request said; see initiateHandshake().
         * @param initiatorDeviceId The requesting device (the frame's fromDeviceId).
         * @param ownDeviceId This device.
         * @return The same 32-byte session key the initiator derived, if
         *         both sides were told the same mode and devices.
         * @throws std::runtime_error on a key of the wrong length or a malformed device id.
         */
        static QByteArray completeAsResponder(
            const QByteArray& ownDhPrivateKey,
            const QByteArray& ownSpkPrivateKey,
            const QByteArray& ownOpkPrivateKey,
            const QByteArray& initiatorDhPublicKey,
            const QByteArray& initiatorEphemeralPublicKey,
            bool ephemeral,
            const QString& initiatorDeviceId,
            const QString& ownDeviceId);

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
         * @param initiatorDevice The initiator's device id.
         * @param responderDevice The responder's device id.
         * @return A 32-byte session key, under a domain that names the
         *         version, the mode, both identities and both devices.
         */
        static QByteArray hkdf(const QVector<QByteArray>& dhOutputs, const QByteArray& initiatorIdentity,
                               const QByteArray& responderIdentity, bool ephemeral,
                               const QString& initiatorDevice, const QString& responderDevice);

        /**
         * @brief The X25519 public key of a private one.
         * @throws std::runtime_error if the key is of the wrong length.
         */
        static QByteArray publicKeyOf(const QByteArray& privateKey);
    };

}
