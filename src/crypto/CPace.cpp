#include "CPace.h"
#include "src/crypto/SecretWipe.h"

#include "src/shared/SecureProtocol.h"

#include <sodium.h>

namespace synapsys::crypto {

namespace {
    const QByteArray kGeneratorTag = QByteArrayLiteral("SynapSYS/link/cpace/v1");
    const QByteArray kIskTag = QByteArrayLiteral("SynapSYS/link/isk/v1");
    const QByteArray kConfirmTag = QByteArrayLiteral("SynapSYS/link/confirm/v1");

    unsigned char* u(QByteArray& b) { return reinterpret_cast<unsigned char*>(b.data()); }
    const unsigned char* cu(const QByteArray& b) { return reinterpret_cast<const unsigned char*>(b.constData()); }

    /** @brief The generator for these words and this session: a point no one knows the logarithm of. */
    QByteArray generatorFor(const QByteArray& password, const QByteArray& sid) {
        QByteArray input = kGeneratorTag;
        network::appendFramed(input, password);
        network::appendFramed(input, sid);

        QByteArray hash(crypto_core_ristretto255_HASHBYTES, 0);
        crypto_generichash(u(hash), static_cast<size_t>(hash.size()), cu(input),
                           static_cast<unsigned long long>(input.size()), nullptr, 0);
        synapsys::crypto::wipeOwned(input);

        QByteArray g(crypto_core_ristretto255_BYTES, 0);
        crypto_core_ristretto255_from_hash(u(g), cu(hash));
        synapsys::crypto::wipeOwned(hash);
        return g;
    }

    char roleByte(CPace::Role role) { return role == CPace::Role::NewDevice ? 'n' : 'o'; }
}

CPace::~CPace() {
    wipe();
}

void CPace::wipe() {
    synapsys::crypto::wipeOwned(scalar_);
}

QByteArray CPace::start(const QByteArray& password, const QByteArray& sid, Role role) {
    if (started_ || password.isEmpty() || sid.isEmpty()) return {};
    started_ = true;
    role_ = role;
    sid_ = sid;

    QByteArray g = generatorFor(password, sid);

    // A fresh scalar per run; a product that is the identity (it cannot be,
    // for a non-zero scalar and a valid point) is refused anyway.
    scalar_ = QByteArray(crypto_core_ristretto255_SCALARBYTES, 0);
    crypto_core_ristretto255_scalar_random(u(scalar_));

    QByteArray share(crypto_core_ristretto255_BYTES, 0);
    const int rc = crypto_scalarmult_ristretto255(u(share), cu(scalar_), cu(g));
    synapsys::crypto::wipeOwned(g);
    if (rc != 0) {
        wipe();
        finished_ = true;
        return {};
    }

    ownShare_ = share;
    return share;
}

QByteArray CPace::finish(const QByteArray& peerShare) {
    if (!started_ || finished_ || scalar_.isEmpty()) return {};
    finished_ = true;

    // A point of the group, not the identity, and not our own share sent back.
    static const QByteArray identity(crypto_core_ristretto255_BYTES, 0);
    if (peerShare.size() != crypto_core_ristretto255_BYTES
        || !crypto_core_ristretto255_is_valid_point(cu(peerShare))
        || sodium_memcmp(peerShare.constData(), identity.constData(), crypto_core_ristretto255_BYTES) == 0
        || sodium_memcmp(peerShare.constData(), ownShare_.constData(), crypto_core_ristretto255_BYTES) == 0) {
        wipe();
        return {};
    }

    QByteArray k(crypto_core_ristretto255_BYTES, 0);
    const int rc = crypto_scalarmult_ristretto255(u(k), cu(scalar_), cu(peerShare));
    wipe();
    if (rc != 0) {
        synapsys::crypto::wipeOwned(k);
        return {};
    }

    // Ya is always the new device's share, so both sides frame the same bytes.
    const QByteArray& ya = role_ == Role::NewDevice ? ownShare_ : peerShare;
    const QByteArray& yb = role_ == Role::NewDevice ? peerShare : ownShare_;

    QByteArray input = kIskTag;
    network::appendFramed(input, sid_);
    network::appendFramed(input, k);
    network::appendFramed(input, ya);
    network::appendFramed(input, yb);
    synapsys::crypto::wipeOwned(k);

    QByteArray isk(kBytes, 0);
    crypto_generichash(u(isk), static_cast<size_t>(isk.size()), cu(input),
                       static_cast<unsigned long long>(input.size()), nullptr, 0);
    synapsys::crypto::wipeOwned(input);
    return isk;
}

QByteArray CPace::confirmTag(const QByteArray& isk, Role role) {
    if (isk.size() != kBytes) return {};

    QByteArray input = kConfirmTag;
    network::appendFramed(input, QByteArray(1, roleByte(role)));

    QByteArray tag(kBytes, 0);
    crypto_generichash(u(tag), static_cast<size_t>(tag.size()), cu(input),
                       static_cast<unsigned long long>(input.size()), cu(isk), static_cast<size_t>(isk.size()));
    return tag;
}

bool CPace::checkTag(const QByteArray& isk, Role peerRole, const QByteArray& tag) {
    if (tag.size() != kBytes) return false;
    QByteArray expected = confirmTag(isk, peerRole);
    if (expected.size() != kBytes) return false;

    const bool ok = sodium_memcmp(expected.constData(), tag.constData(), kBytes) == 0;
    synapsys::crypto::wipeOwned(expected);
    return ok;
}

} // namespace synapsys::crypto
