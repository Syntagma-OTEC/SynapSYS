#include "DmHandshakeService.h"
#include "src/shared/SecureProtocol.h"

#include <sodium.h>

#include <QRegularExpression>
#include <QVector>
#include <stdexcept>

namespace synapsys::network {

namespace {
    bool verifySig(const QByteArray& signature, const QByteArray& message, const QByteArray& publicKey) {
        return signature.size() == crypto_sign_BYTES && publicKey.size() == crypto_sign_PUBLICKEYBYTES
            && crypto_sign_verify_detached(reinterpret_cast<const unsigned char*>(signature.constData()),
                                           reinterpret_cast<const unsigned char*>(message.constData()),
                                           static_cast<unsigned long long>(message.size()),
                                           reinterpret_cast<const unsigned char*>(publicKey.constData())) == 0;
    }

    bool isDeviceId(const QString& id) {
        static const QRegularExpression shape(QStringLiteral("\\A[0-9a-f]{32}\\z"));
        return shape.match(id).hasMatch();
    }
}

const DmDeviceBundle* DmHandshakeService::VerifiedBundle::find(const QString& deviceId) const {
    const QByteArray id = deviceId.toLatin1();
    for (const DmDeviceBundle& d : devices)
        if (d.deviceId == id) return &d;
    return nullptr;
}

DmHandshakeService::VerifiedBundle DmHandshakeService::verifyBundle(
    const QByteArray& serverIdentityPublicKey,
    const QByteArray& userIdBytes,
    const QByteArray& dhPublicKey,
    const QByteArray& signPublicKey,
    const DeviceList& list,
    const QList<DmDeviceBundle>& devices,
    qint64 timestampMs,
    const QByteArray& serverSignature)
{
    // Lengths and shapes first: every verify and every DH below reads a fixed
    // number of bytes from where it is pointed, and none of these came from this side.
    if (dhPublicKey.size() != crypto_scalarmult_BYTES || signPublicKey.size() != crypto_sign_PUBLICKEYBYTES
        || serverSignature.size() != crypto_sign_BYTES || serverIdentityPublicKey.size() != crypto_sign_PUBLICKEYBYTES)
        throw std::runtime_error("Bundle has key material of the wrong length");

    if (!list.isWellFormed(true))
        throw std::runtime_error("Bundle carries a malformed device list");

    if (devices.size() > list.ids.size())
        throw std::runtime_error("Bundle has more devices than its list");

    for (int i = 0; i < devices.size(); ++i) {
        const DmDeviceBundle& d = devices.at(i);
        const QString id = QString::fromLatin1(d.deviceId);

        if (!isDeviceId(id) || !list.contains(id))
            throw std::runtime_error("Bundle names a device that is not on its list");
        if (i > 0 && !(devices.at(i - 1).deviceId < d.deviceId))
            throw std::runtime_error("Bundle devices are not sorted and unique");
        if (d.spkPublicKey.size() != crypto_scalarmult_BYTES || d.spkSignature.size() != crypto_sign_BYTES
            || (!d.opkPublicKey.isEmpty() && d.opkPublicKey.size() != crypto_scalarmult_BYTES))
            throw std::runtime_error("Bundle has key material of the wrong length");
    }

    // From the pinned server, as it is: identity, list and every part.
    const QByteArray transcript = dmBundleTranscript(userIdBytes, dhPublicKey, signPublicKey, list.version,
                                                     list.signature, devices, timestampMs);
    if (!verifySig(serverSignature, transcript, serverIdentityPublicKey))
        throw std::runtime_error("Server signature invalid — bundle doesn't match pinned server identity");

    // The list is the account's own: the server cannot add a device to it.
    if (!list.verify(signPublicKey, serverIdentityPublicKey, QString::fromLatin1(userIdBytes)))
        throw std::runtime_error("Device list signature invalid — refusing to trust this bundle");

    // Each signed prekey for this account, on this server, for this device:
    // one published for another device does not pass as this one's.
    for (const DmDeviceBundle& d : devices) {
        const QByteArray spkMessage = signedPrekeyMessage(serverIdentityPublicKey, userIdBytes, d.deviceId,
                                                          d.spkKeyId, d.spkPublicKey);
        if (!verifySig(d.spkSignature, spkMessage, signPublicKey))
            throw std::runtime_error("Signed prekey signature invalid — refusing to trust this bundle");
    }

    VerifiedBundle out;
    out.list = list;
    out.devices = devices;
    return out;
}

DmHandshakeService::HandshakeResult DmHandshakeService::initiateHandshake(
    const QByteArray& ownDhPrivateKey,      // our IK_dh private
    const QByteArray& targetDhPublicKey,    // their IK_dh
    const QByteArray& targetSpkPublicKey,
    bool hasOpk,
    const QByteArray& targetOpkPublicKey,
    bool ephemeral,
    const QString& ownDeviceId,
    const QString& targetDeviceId)
{
    if (!isDeviceId(ownDeviceId) || !isDeviceId(targetDeviceId))
        throw std::runtime_error("X3DH: malformed device id");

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
    result.sessionKey         = hkdf(dhOutputs, publicKeyOf(ownDhPrivateKey), targetDhPublicKey, ephemeral,
                                     ownDeviceId, targetDeviceId);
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
    bool ephemeral,
    const QString& initiatorDeviceId,
    const QString& ownDeviceId)
{
    if (!isDeviceId(initiatorDeviceId) || !isDeviceId(ownDeviceId))
        throw std::runtime_error("X3DH: malformed device id");

    QVector<QByteArray> dhOutputs;
    dhOutputs.push_back(dh(ownSpkPrivateKey, initiatorDhPublicKey));            // DH1
    dhOutputs.push_back(dh(ownDhPrivateKey, initiatorEphemeralPublicKey));       // DH2
    dhOutputs.push_back(dh(ownSpkPrivateKey, initiatorEphemeralPublicKey));      // DH3
    if (!ownOpkPrivateKey.isEmpty())
        dhOutputs.push_back(dh(ownOpkPrivateKey, initiatorEphemeralPublicKey));  // DH4

    return hkdf(dhOutputs, initiatorDhPublicKey, publicKeyOf(ownDhPrivateKey), ephemeral,
                initiatorDeviceId, ownDeviceId);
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
                                    const QByteArray& responderIdentity, bool ephemeral,
                                    const QString& initiatorDevice, const QString& responderDevice) {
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

    // Fixed lengths after the tag, then the device ids framed, so nothing in
    // it can be read two ways. The mode is in it because the request carries
    // it in clear: a relay that changes it leaves the two sides with
    // different keys. So are both devices: a key agreed with one device is
    // no key for another.
    QByteArray info("SynapSYS-X3DH-v3", 17);   // with its terminating zero
    info += static_cast<char>(ephemeral ? 1 : 0);
    info += initiatorIdentity;
    info += responderIdentity;
    appendFramed(info, initiatorDevice.toLatin1());
    appendFramed(info, responderDevice.toLatin1());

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
