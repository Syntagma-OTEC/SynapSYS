#pragma once

#include <sodium.h>
#include <QByteArray>
#include <QVector>
#include <stdexcept>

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
            const QByteArray& serverSignature)
        {
            if (crypto_sign_verify_detached(
                    reinterpret_cast<const unsigned char*>(spkSignature.constData()),
                    reinterpret_cast<const unsigned char*>(spkPublicKey.constData()), spkPublicKey.size(),
                    reinterpret_cast<const unsigned char*>(signPublicKey.constData())
                ) != 0) {
                throw std::runtime_error("Signed prekey signature invalid — refusing to trust this bundle");
            }

            QByteArray signedPayload;
            signedPayload += userIdBytes;
            signedPayload += dhPublicKey;
            signedPayload += signPublicKey;
            signedPayload += spkPublicKey;
            signedPayload += spkSignature;
            signedPayload += QByteArray::number(spkKeyId);
            if (hasOpk) {
                signedPayload += opkPublicKey;
                signedPayload += QByteArray::number(opkKeyId);
            }
            signedPayload += QByteArray::number(timestampMs);

            if (crypto_sign_verify_detached(
                    reinterpret_cast<const unsigned char*>(serverSignature.constData()),
                    reinterpret_cast<const unsigned char*>(signedPayload.constData()), signedPayload.size(),
                    reinterpret_cast<const unsigned char*>(serverIdentityPublicKey.constData())
                ) != 0) {
                throw std::runtime_error("Server signature invalid — bundle doesn't match pinned server identity");
            }
        }

        // Initiator side. Call only after verifyBundle() succeeded on the target's bundle.
        static HandshakeResult initiateHandshake(
            const QByteArray& ownDhPrivateKey,      // our IK_dh private
            const QByteArray& targetDhPublicKey,    // their IK_dh
            const QByteArray& targetSpkPublicKey,
            bool hasOpk,
            const QByteArray& targetOpkPublicKey)
        {
            QByteArray ekPub(crypto_box_PUBLICKEYBYTES, 0);
            QByteArray ekPriv(crypto_box_SECRETKEYBYTES, 0);
            crypto_box_keypair(
                reinterpret_cast<unsigned char*>(ekPub.data()),
                reinterpret_cast<unsigned char*>(ekPriv.data())
            );

            QVector<QByteArray> dhOutputs;
            dhOutputs.push_back(dh(ownDhPrivateKey, targetSpkPublicKey));   // DH1
            dhOutputs.push_back(dh(ekPriv, targetDhPublicKey));            // DH2
            dhOutputs.push_back(dh(ekPriv, targetSpkPublicKey));           // DH3
            if (hasOpk)
                dhOutputs.push_back(dh(ekPriv, targetOpkPublicKey));       // DH4

            HandshakeResult result;
            result.sessionKey         = hkdf(dhOutputs);
            result.ephemeralPublicKey = ekPub;

            sodium_memzero(ekPriv.data(), ekPriv.size());
            return result;
        }

        // Responder side. ownOpkPrivateKey should be empty if the initiator's message
        // indicates no OPK was used (must match what initiateHandshake did).
        static QByteArray completeAsResponder(
            const QByteArray& ownDhPrivateKey,
            const QByteArray& ownSpkPrivateKey,
            const QByteArray& ownOpkPrivateKey,          // empty if none used
            const QByteArray& initiatorDhPublicKey,
            const QByteArray& initiatorEphemeralPublicKey)
        {
            QVector<QByteArray> dhOutputs;
            dhOutputs.push_back(dh(ownSpkPrivateKey, initiatorDhPublicKey));            // DH1
            dhOutputs.push_back(dh(ownDhPrivateKey, initiatorEphemeralPublicKey));       // DH2
            dhOutputs.push_back(dh(ownSpkPrivateKey, initiatorEphemeralPublicKey));      // DH3
            if (!ownOpkPrivateKey.isEmpty())
                dhOutputs.push_back(dh(ownOpkPrivateKey, initiatorEphemeralPublicKey));  // DH4

            return hkdf(dhOutputs);
        }

    private:
        static QByteArray dh(const QByteArray& privateKey, const QByteArray& publicKey) {
            QByteArray shared(crypto_scalarmult_BYTES, 0);
            if (crypto_scalarmult(
                    reinterpret_cast<unsigned char*>(shared.data()),
                    reinterpret_cast<const unsigned char*>(privateKey.constData()),
                    reinterpret_cast<const unsigned char*>(publicKey.constData())
                ) != 0) {
                throw std::runtime_error("X3DH: Diffie-Hellman computation failed (invalid public key?)");
            }
            return shared;
        }

        static QByteArray hkdf(const QVector<QByteArray>& dhOutputs) {
            QByteArray ikm;
            for (const QByteArray& dh : dhOutputs) ikm += dh;

            QByteArray prk(crypto_kdf_hkdf_sha256_KEYBYTES, 0);
            crypto_kdf_hkdf_sha256_extract(
                reinterpret_cast<unsigned char*>(prk.data()),
                nullptr, 0,   // no salt; IKM entropy from X25519 DH is already sufficient
                reinterpret_cast<const unsigned char*>(ikm.constData()), ikm.size()
            );
            sodium_memzero(ikm.data(), ikm.size());

            QByteArray sessionKey(32, 0);
            const char info[] = "SynapSYS-X3DH-v1";
            crypto_kdf_hkdf_sha256_expand(
                reinterpret_cast<unsigned char*>(sessionKey.data()), sessionKey.size(),
                info, sizeof(info) - 1,
                reinterpret_cast<const unsigned char*>(prk.constData())
            );
            sodium_memzero(prk.data(), prk.size());

            return sessionKey;
        }
    };

}