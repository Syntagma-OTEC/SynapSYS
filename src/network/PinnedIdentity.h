/**
* @file PinnedIdentity.h
 * @brief The server's pinned Ed25519 public key, hardcoded at build time.
 * @author SashexSRB
 *
 * This is the trust anchor for the handshake. If this doesn't match the key
 * ServerIdentity actually holds, the client will refuse to connect. When you
 * rotate the server's identity key, this constant must be updated and the
 * client rebuilt/redistributed.
 */

#pragma once

#include <sodium.h>
#include <QByteArray>

namespace nerv::network {

    // Output of tools/gen_identity_key.cpp, base64, safe to be public.
    inline const QByteArray SERVER_IDENTITY_PUBKEY_B64 =
        "VnfQE32QyU8p3NX61YfkPTFhJ1cKJ3XcPLm8PfLcM/s=";

    /**
     * Verifies a detached Ed25519 signature against the pinned server public key.
     * @return true if the signature is valid, false otherwise.
     */
    inline bool verifyServerSignature(const QByteArray& message, const QByteArray& signature) {
        QByteArray pubKey = QByteArray::fromBase64(SERVER_IDENTITY_PUBKEY_B64.toLatin1());
        if (pubKey.size() != crypto_sign_PUBLICKEYBYTES || signature.size() != crypto_sign_BYTES)
            return false;

        return crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(signature.constData()),
            reinterpret_cast<const unsigned char*>(message.constData()), message.size(),
            reinterpret_cast<const unsigned char*>(pubKey.constData())
        ) == 0;
    }

}