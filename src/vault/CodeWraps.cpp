#include "CodeWraps.h"
#include "src/crypto/SecretWipe.h"

#include "src/shared/SecureProtocol.h"
#include "src/shared/LoginCredential.h"

#include <QJsonDocument>
#include <sodium.h>

#include <stdexcept>

namespace synapsys::network::CodeWraps {

namespace {
    constexpr int kNonceBytes = crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
    constexpr int kMacBytes = crypto_aead_xchacha20poly1305_ietf_ABYTES;

    /** @brief A code's wrap of CK is always exactly this long. */
    constexpr int kWrapBlobBytes = kNonceBytes + kKeyBytes + kMacBytes;

    /** @brief Base64 of exactly @p size bytes (any size when 0), or nothing. */
    std::optional<QByteArray> strictBase64(const QJsonValue& value, int size, int maxSize = 0) {
        if (!value.isString()) return std::nullopt;
        auto decoded = QByteArray::fromBase64Encoding(value.toString().toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (!decoded) return std::nullopt;
        if ((size > 0 && decoded.decoded.size() != size) || (maxSize > 0 && decoded.decoded.size() > maxSize))
            return std::nullopt;
        return decoded.decoded;
    }

    /** @return nonce || XChaCha20-Poly1305(key, ad, plain); empty for a key of the wrong size. */
    QByteArray seal(const QByteArray& key, const QByteArray& ad, const QByteArray& plain) {
        if (key.size() != kKeyBytes || sodium_init() < 0) return {};

        QByteArray out(kNonceBytes + plain.size() + kMacBytes, Qt::Uninitialized);
        randombytes_buf(out.data(), kNonceBytes);
        unsigned long long cipherLen = 0;
        crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char*>(out.data() + kNonceBytes), &cipherLen,
            reinterpret_cast<const unsigned char*>(plain.constData()), static_cast<unsigned long long>(plain.size()),
            reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
            nullptr, reinterpret_cast<const unsigned char*>(out.constData()),
            reinterpret_cast<const unsigned char*>(key.constData()));
        out.resize(kNonceBytes + static_cast<int>(cipherLen));
        return out;
    }

    /** @return The plaintext, or nothing when it does not open under that key and AD. */
    std::optional<QByteArray> open(const QByteArray& key, const QByteArray& ad, const QByteArray& blob) {
        if (key.size() != kKeyBytes || blob.size() < kNonceBytes + kMacBytes || sodium_init() < 0) return std::nullopt;

        QByteArray plain(blob.size() - kNonceBytes - kMacBytes, Qt::Uninitialized);
        unsigned long long plainLen = 0;
        const int rc = crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char*>(plain.data()), &plainLen, nullptr,
            reinterpret_cast<const unsigned char*>(blob.constData() + kNonceBytes),
            static_cast<unsigned long long>(blob.size() - kNonceBytes),
            reinterpret_cast<const unsigned char*>(ad.constData()), static_cast<unsigned long long>(ad.size()),
            reinterpret_cast<const unsigned char*>(blob.constData()), reinterpret_cast<const unsigned char*>(key.constData()));
        if (rc != 0) {
            synapsys::crypto::wipeOwned(plain);
            return std::nullopt;
        }
        plain.resize(static_cast<int>(plainLen));
        return plain;
    }

    void appendU32(QByteArray& out, quint32 v) {
        out.append(static_cast<char>((v >> 24) & 0xFF));
        out.append(static_cast<char>((v >> 16) & 0xFF));
        out.append(static_cast<char>((v >> 8) & 0xFF));
        out.append(static_cast<char>(v & 0xFF));
    }
}

// --- Shapes ---

QJsonObject Wrap::toJson() const {
    return QJsonObject{ { "salt", QString::fromLatin1(salt.toBase64()) }, { "blob", QString::fromLatin1(blob.toBase64()) } };
}

std::optional<Wrap> Wrap::fromJson(const QJsonValue& value) {
    const QJsonObject obj = value.toObject();
    const auto salt = strictBase64(obj.value("salt"), kSaltBytes);
    const auto blob = strictBase64(obj.value("blob"), kWrapBlobBytes);
    if (!salt || !blob) return std::nullopt;
    return Wrap{ *salt, *blob };
}

QJsonObject Keyring::toJson() const {
    return QJsonObject{ { "version", static_cast<double>(version) }, { "blob", QString::fromLatin1(blob.toBase64()) } };
}

std::optional<Keyring> Keyring::fromJson(const QJsonValue& value) {
    const QJsonObject obj = value.toObject();
    const double v = obj.value("version").toDouble(0);
    if (v < 1 || v > 4294967295.0 || v != static_cast<double>(static_cast<qint64>(v))) return std::nullopt;
    const auto blob = strictBase64(obj.value("blob"), 0, kMaxKeyringBlobBytes);
    if (!blob || blob->size() < kNonceBytes + kMacBytes + 2) return std::nullopt;
    return Keyring{ static_cast<quint32>(v), *blob };
}

void Opening::wipe() {
    synapsys::crypto::wipeOwned(admit);
}

std::optional<Opening> Opening::fromJson(const QJsonObject& answer) {
    const QJsonObject wrap = answer.value("codeWrap").toObject();
    const auto w = Wrap::fromJson(wrap);
    const auto k = Keyring::fromJson(answer.value("keyring"));
    const auto admit = strictBase64(answer.value("admit"), kAdmitBytes);
    const double slot = wrap.value("slot").toDouble(-1);
    if (!w || !k || !admit || slot < 0 || slot >= kSlots || slot != static_cast<double>(static_cast<int>(slot)))
        return std::nullopt;
    return Opening{ *w, static_cast<int>(slot), *k, *admit };
}

bool Material::isValid() const {
    return ck.size() == kKeyBytes && !ringPlain.isEmpty() && version >= 1
        && serverKey.size() == crypto_sign_PUBLICKEYBYTES && !userId.isEmpty();
}

void Material::wipe() {
    synapsys::crypto::wipeOwned(ck);
    synapsys::crypto::wipeOwned(ringPlain);
}

void Restored::wipe() {
    keys.wipe();
    if (identity) DmIdentityService::wipe(*identity);
    identity.reset();
    gate = QJsonObject();
}

// --- Keys and data ---

QByteArray kek(const QString& code, const QByteArray& salt) {
    const QString normal = synapsys::auth::normalizedBackupCode(code);
    if (normal.isEmpty() || salt.size() != kSaltBytes) return {};
    static_assert(kSaltBytes == crypto_pwhash_SALTBYTES, "a slot's salt is Argon2id's");

    // Under a domain of its own, with the terminating zero: never the verifier's derivation.
    QByteArray secret("SynapSYS/codes/ck-wrap/v1", 26);
    secret += normal.toLatin1();
    QByteArray out;
    try {
        out = synapsys::auth::detail::argon2id(secret, reinterpret_cast<const unsigned char*>(salt.constData()));
    } catch (...) {
        synapsys::crypto::wipeOwned(secret);
        throw;
    }
    synapsys::crypto::wipeOwned(secret);
    return out;
}

QByteArray ckAssociatedData(const QByteArray& serverKey, const QString& userId, int slot) {
    QByteArray ad = QByteArrayLiteral("SynapSYS/codes/ck/v1");
    appendFramed(ad, serverKey);
    appendFramed(ad, userId.toUtf8());
    ad.append(static_cast<char>(slot & 0xFF));
    return ad;
}

QByteArray ringKey(const QByteArray& ck) {
    if (ck.size() != kKeyBytes || sodium_init() < 0) return {};
    static const QByteArray label = QByteArrayLiteral("SynapSYS/codes/ring/v1");
    QByteArray out(kKeyBytes, 0);
    crypto_generichash(reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()),
                       reinterpret_cast<const unsigned char*>(label.constData()), static_cast<unsigned long long>(label.size()),
                       reinterpret_cast<const unsigned char*>(ck.constData()), static_cast<size_t>(ck.size()));
    return out;
}

QByteArray ringAssociatedData(const QByteArray& serverKey, const QString& userId, quint32 version) {
    QByteArray ad = QByteArrayLiteral("SynapSYS/codes/ring/v1");
    appendFramed(ad, serverKey);
    appendFramed(ad, userId.toUtf8());
    appendU32(ad, version);
    return ad;
}

std::optional<Wrap> wrapCk(const QString& code, int slot, const QByteArray& ck,
                           const QByteArray& serverKey, const QString& userId) {
    if (slot < 0 || slot >= kSlots || ck.size() != kKeyBytes || sodium_init() < 0) return std::nullopt;

    Wrap wrap;
    wrap.salt = QByteArray(kSaltBytes, 0);
    randombytes_buf(wrap.salt.data(), static_cast<size_t>(wrap.salt.size()));
    QByteArray key = kek(code, wrap.salt);
    if (key.isEmpty()) return std::nullopt;

    wrap.blob = seal(key, ckAssociatedData(serverKey, userId, slot), ck);
    synapsys::crypto::wipeOwned(key);
    if (wrap.blob.size() != kWrapBlobBytes) return std::nullopt;
    return wrap;
}

std::optional<QByteArray> openCk(const QString& code, const Wrap& wrap, int slot,
                                 const QByteArray& serverKey, const QString& userId) {
    if (slot < 0 || slot >= kSlots || wrap.blob.size() != kWrapBlobBytes) return std::nullopt;

    QByteArray key = kek(code, wrap.salt);
    if (key.isEmpty()) return std::nullopt;
    std::optional<QByteArray> ck = open(key, ckAssociatedData(serverKey, userId, slot), wrap.blob);
    synapsys::crypto::wipeOwned(key);
    if (ck && ck->size() != kKeyBytes) {
        synapsys::crypto::wipeOwned(*ck);
        return std::nullopt;
    }
    return ck;
}

QByteArray sealKeyring(const QByteArray& ck, const QByteArray& plain, quint32 version,
                       const QByteArray& serverKey, const QString& userId) {
    if (plain.isEmpty() || version < 1 || plain.size() + kNonceBytes + kMacBytes > kMaxKeyringBlobBytes) return {};
    QByteArray key = ringKey(ck);
    const QByteArray blob = seal(key, ringAssociatedData(serverKey, userId, version), plain);
    synapsys::crypto::wipeOwned(key);
    return blob;
}

std::optional<QByteArray> openKeyring(const QByteArray& ck, const QByteArray& blob, quint32 version,
                                      const QByteArray& serverKey, const QString& userId) {
    QByteArray key = ringKey(ck);
    std::optional<QByteArray> plain = open(key, ringAssociatedData(serverKey, userId, version), blob);
    synapsys::crypto::wipeOwned(key);
    return plain;
}

QByteArray keyringPlaintext(const AccountKeys::Keys& keys, const DmIdentityService::Identity* identity,
                            const QJsonObject& gate) {
    // toJson() never carries who has not acknowledged the pair: that is this device's own business.
    QJsonObject obj = AccountKeys::toJson(keys, true);
    if (identity) obj["ident"] = DmIdentityService::toJson(*identity);
    if (!gate.isEmpty()) obj["gate"] = gate;
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}

std::optional<Restored> parseKeyringPlaintext(const QByteArray& plain) {
    const QJsonObject obj = QJsonDocument::fromJson(plain).object();
    std::optional<AccountKeys::Keys> keys = AccountKeys::fromJson(obj);
    if (!keys) return std::nullopt;

    Restored out;
    out.keys = *keys;
    keys->wipe();
    if (obj.contains("ident")) out.identity = DmIdentityService::fromJson(obj.value("ident"));

    // Checked where it is taken (SyncGate::parseSeed()).
    if (obj.value("gate").isObject()) out.gate = obj.value("gate").toObject();
    return out;
}

Made makeAll(const QStringList& codes, const Material& material) {
    Made made;
    if (codes.size() != kSlots || !material.isValid()) return made;

    for (int slot = 0; slot < kSlots; ++slot) {
        const std::optional<Wrap> wrap = wrapCk(codes.at(slot), slot, material.ck, material.serverKey, material.userId);
        if (!wrap) return Made{};
        made.wraps.append(wrap->toJson());
    }

    const QByteArray blob = sealKeyring(material.ck, material.ringPlain, material.version, material.serverKey, material.userId);
    if (blob.isEmpty()) return Made{};
    made.keyring = Keyring{ material.version, blob }.toJson();
    made.ok = true;
    return made;
}

QByteArray setIdOf(const QStringList& verifiers) {
    if (verifiers.isEmpty()) return {};

    crypto_generichash_state state;
    crypto_generichash_init(&state, nullptr, 0, crypto_generichash_BYTES);
    static const QByteArray domain = QByteArrayLiteral("SynapSYS/codes/set/v1") + '\0';
    crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(domain.constData()),
                              static_cast<unsigned long long>(domain.size()));

    // What the server keeps of each: "b2:" and the hash of the verifier's bytes, as hex.
    for (const QString& verifier : verifiers) {
        const QByteArray hex = verifier.toLatin1();
        if (hex.size() != 2 * kKeyBytes || hex.toLower() != hex) return {};
        const QByteArray raw = QByteArray::fromHex(hex);
        if (raw.size() != kKeyBytes || raw.toHex() != hex) return {};

        unsigned char digest[crypto_generichash_BYTES];
        crypto_generichash(digest, sizeof(digest), reinterpret_cast<const unsigned char*>(raw.constData()),
                           static_cast<unsigned long long>(raw.size()), nullptr, 0);
        const QByteArray entry = QByteArrayLiteral("b2:") + QByteArray(reinterpret_cast<const char*>(digest), sizeof(digest)).toHex() + '\n';
        crypto_generichash_update(&state, reinterpret_cast<const unsigned char*>(entry.constData()),
                                  static_cast<unsigned long long>(entry.size()));
    }

    QByteArray out(crypto_generichash_BYTES, '\0');
    crypto_generichash_final(&state, reinterpret_cast<unsigned char*>(out.data()), static_cast<size_t>(out.size()));
    return out;
}


}
