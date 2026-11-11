#include "DmHandshakeService.h"
#include "SecureProtocol.h"

#include <sodium.h>

#include <QVector>
#include <stdexcept>

namespace synapsys::network {

void DmHandshakeService::verifyBundle(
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
    // Lengths first: every verify and every DH below reads a fixed number of
    // bytes from where it is pointed, and none of these came from this side.
    if (dhPublicKey.size() != crypto_scalarmult_BYTES || signPublicKey.size() != crypto_sign_PUBLICKEYBYTES
        || spkPublicKey.size() != crypto_scalarmult_BYTES || spkSignature.size() != crypto_sign_BYTES
        || serverSignature.size() != crypto_sign_BYTES || serverIdentityPublicKey.size() != crypto_sign_PUBLICKEYBYTES
        || (hasOpk && opkPublicKey.size() != crypto_scalarmult_BYTES)) {
        throw std::runtime_error("Bundle has key material of the wrong length");
    }

    // Signed for this account on this server: a prekey published for someone
    // else, or on another server, does not pass as theirs here.
    const QByteArray spkMessage = signedPrekeyMessage(serverIdentityPublicKey, userIdBytes, spkKeyId, spkPublicKey);
    if (crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(spkSignature.constData()),
            reinterpret_cast<const unsigned char*>(spkMessage.constData()), spkMessage.size(),
            reinterpret_cast<const unsigned char*>(signPublicKey.constData())
        ) != 0) {
        throw std::runtime_error("Signed prekey signature invalid — refusing to trust this bundle");
    }

    const QByteArray signedPayload = synapsys::network::dmBundleTranscript(
        userIdBytes, dhPublicKey, signPublicKey, spkPublicKey, spkSignature, spkKeyId,
        hasOpk ? opkPublicKey : QByteArray(), opkKeyId, timestampMs);

    if (crypto_sign_verify_detached(
            reinterpret_cast<const unsigned char*>(serverSignature.constData()),
            reinterpret_cast<const unsigned char*>(signedPayload.constData()), signedPayload.size(),
            reinterpret_cast<const unsigned char*>(serverIdentityPublicKey.constData())
        ) != 0) {
        throw std::runtime_error("Server signature invalid — bundle doesn't match pinned server identity");
    }
}

DmHandshakeService::HandshakeResult DmHandshakeService::initiateHandshake(
    const QByteArray& ownDhPrivateKey,      // our IK_dh private
    const QByteArray& targetDhPublicKey,    // their IK_dh
    const QByteArray& targetSpkPublicKey,
    bool hasOpk,
    const QByteArray& targetOpkPublicKey,
    bool ephemeral)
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
    result.sessionKey         = hkdf(dhOutputs, publicKeyOf(ownDhPrivateKey), targetDhPublicKey, ephemeral);
    result.ephemeralPublicKey = ekPub;

    sodium_memzero(ekPriv.data(), ekPriv.size());
    return result;
}

QByteArray DmHandshakeService::completeAsResponder(
    const QByteArray& ownDhPrivateKey,
    const QByteArray& ownSpkPrivateKey,
    const QByteArray& ownOpkPrivateKey,          // empty if none used
    const QByteArray& initiatorDhPublicKey,
    const QByteArray& initiatorEphemeralPublicKey,
    bool ephemeral)
{
    QVector<QByteArray> dhOutputs;
    dhOutputs.push_back(dh(ownSpkPrivateKey, initiatorDhPublicKey));            // DH1
    dhOutputs.push_back(dh(ownDhPrivateKey, initiatorEphemeralPublicKey));       // DH2
    dhOutputs.push_back(dh(ownSpkPrivateKey, initiatorEphemeralPublicKey));      // DH3
    if (!ownOpkPrivateKey.isEmpty())
        dhOutputs.push_back(dh(ownOpkPrivateKey, initiatorEphemeralPublicKey));  // DH4

    return hkdf(dhOutputs, initiatorDhPublicKey, publicKeyOf(ownDhPrivateKey), ephemeral);
}

// --- Primitives ---

QByteArray DmHandshakeService::dh(const QByteArray& privateKey, const QByteArray& publicKey) {
    if (privateKey.size() != crypto_scalarmult_SCALARBYTES || publicKey.size() != crypto_scalarmult_BYTES)
        throw std::runtime_error("X3DH: key of the wrong length");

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

QByteArray DmHandshakeService::publicKeyOf(const QByteArray& privateKey) {
    if (privateKey.size() != crypto_scalarmult_SCALARBYTES)
        throw std::runtime_error("X3DH: key of the wrong length");

    QByteArray pub(crypto_scalarmult_BYTES, 0);
    crypto_scalarmult_base(reinterpret_cast<unsigned char*>(pub.data()),
                           reinterpret_cast<const unsigned char*>(privateKey.constData()));
    return pub;
}

QByteArray DmHandshakeService::hkdf(const QVector<QByteArray>& dhOutputs, const QByteArray& initiatorIdentity,
                                    const QByteArray& responderIdentity, bool ephemeral) {
    if (initiatorIdentity.size() != crypto_scalarmult_BYTES || responderIdentity.size() != crypto_scalarmult_BYTES)
        throw std::runtime_error("X3DH: identity key of the wrong length");

    QByteArray ikm;
    for (const QByteArray& dh : dhOutputs) ikm += dh;

    QByteArray prk(crypto_kdf_hkdf_sha256_KEYBYTES, 0);
    crypto_kdf_hkdf_sha256_extract(
        reinterpret_cast<unsigned char*>(prk.data()),
        nullptr, 0,   // no salt; IKM entropy from X25519 DH is already sufficient
        reinterpret_cast<const unsigned char*>(ikm.constData()), ikm.size()
    );
    sodium_memzero(ikm.data(), ikm.size());

    // Fixed lengths after the tag, so nothing in it can be read two ways.
    // The mode is in it because the request carries it in clear: a relay
    // that changes it leaves the two sides with different keys.
    QByteArray info("SynapSYS-X3DH-v2", 17);   // with its terminating zero
    info += static_cast<char>(ephemeral ? 1 : 0);
    info += initiatorIdentity;
    info += responderIdentity;

    QByteArray sessionKey(32, 0);
    crypto_kdf_hkdf_sha256_expand(
        reinterpret_cast<unsigned char*>(sessionKey.data()), sessionKey.size(),
        info.constData(), static_cast<size_t>(info.size()),
        reinterpret_cast<const unsigned char*>(prk.constData())
    );
    sodium_memzero(prk.data(), prk.size());

    return sessionKey;
}

} // namespace synapsys::network
