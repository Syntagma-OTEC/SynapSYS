/**
 * @file CodeWraps.h
 * @brief What the backup codes wrap on the server: the code key, and under it the keyring (recovery on any device, 17d-3).
 * @author SashexSRB
 *
 * A backup code recovers the account on any device, with its history: the
 * code opens the account's code key (CK, AccountKeys.h) as the server keeps
 * it for that code's slot, CK opens the keyring wrap (every SK the account
 * has had, and the DM identity), and the ring opens the sealed sync log.
 * The password never wraps either: a password is guessable offline by
 * whoever holds the wrap; a code's 60 random bits are not.
 *
 * Per code slot i (0..7, the order of the verifiers sent with the set):
 *
 *   KEK_i      = Argon2id("SynapSYS/codes/ck-wrap/v1\0" || normalized code, salt_i (16 random bytes),
 *                         the limits of backupCodeVerifier(), 32 bytes)
 *   codeWrap_i = nonce (24) || XChaCha20-Poly1305(KEK_i, AD_ck, CK)
 *   AD_ck      = "SynapSYS/codes/ck/v1" || framed(serverKey) || framed(userId) || slot (1 byte)
 *
 * The verifier the server holds is Argon2id under a fixed salt and no
 * prefix, so it opens no wrap.
 *
 *   K_ring      = BLAKE2b-256(key = CK, "SynapSYS/codes/ring/v1")
 *   keyringWrap = nonce (24) || XChaCha20-Poly1305(K_ring, AD_ring, plaintext)
 *   AD_ring     = "SynapSYS/codes/ring/v1" || framed(serverKey) || framed(userId) || version (4 bytes big-endian)
 *   plaintext   = AccountKeys::toJson(keys, true) plus "ident": {dh, sign} (the DM identity's private keys)
 *
 * (framed = 4-byte big-endian length, then the bytes, as appendFramed().)
 * The identity rides in the keyring wrap (coordinator, 2026-11-12) so a
 * recovering device holds it before it is linked: the sync log, which also
 * carries it (`ident:dm`), is read only once linked.
 *
 * Stored on the server as {salt, blob} per slot and {version, blob}, all
 * base64; the server reads neither.
 */

#pragma once

#include "AccountKeys.h"
#include "src/crypto/DmIdentityService.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace synapsys::network::CodeWraps {

    /** @brief Bytes of a slot's Argon2id salt. */
    inline constexpr int kSaltBytes = 16;

    /** @brief Bytes of CK and of every key made here. */
    inline constexpr int kKeyBytes = 32;

    /** @brief Bytes of an admit token. */
    inline constexpr int kAdmitBytes = 32;

    /** @brief Slots in a set: one per code. */
    inline constexpr int kSlots = 8;

    /** @brief The longest keyring wrap the server keeps. */
    inline constexpr int kMaxKeyringBlobBytes = 48 * 1024;

    /** @brief One code's wrap of CK. */
    struct Wrap {
        QByteArray salt;   ///< kSaltBytes.
        QByteArray blob;   ///< nonce || ciphertext of CK.

        /** @return {salt, blob} in base64. */
        QJsonObject toJson() const;

        /** @return It, strictly: salt of kSaltBytes, blob of 24 + 32 + 16 bytes; nothing otherwise. */
        static std::optional<Wrap> fromJson(const QJsonValue& value);
    };

    /** @brief The keyring wrap. */
    struct Keyring {
        quint32 version = 0;   ///< The keys' version, from 1.
        QByteArray blob;

        /** @return {version, blob in base64}. */
        QJsonObject toJson() const;

        /** @return It, strictly; nothing for a version below 1 or a blob that cannot be one. */
        static std::optional<Keyring> fromJson(const QJsonValue& value);
    };

    /** @brief What a recovery or BACKUP_CODE_OPEN answer hands out for the code that matched. */
    struct Opening {
        Wrap wrap;
        int slot = -1;         ///< 0..kSlots-1.
        Keyring keyring;
        QByteArray admit;      ///< kAdmitBytes: lets this device add itself to the list once.

        /** @brief Zeroes the admit token (the rest opens nothing without the code). */
        void wipe();

        /** @return The answer's {codeWrap {salt, blob, slot}, keyring {version, blob}, admit}; nothing when absent or off. */
        static std::optional<Opening> fromJson(const QJsonObject& answer);
    };

    /** @brief What wraps are made of: CK, the keyring's plaintext, and whose they are. Wipe with wipe(). */
    struct Material {
        QByteArray ck;
        QByteArray ringPlain;  ///< keyringPlaintext().
        quint32 version = 0;   ///< The keys' version.
        QByteArray serverKey;
        QString userId;

        bool isValid() const;
        void wipe();
    };

    /** @brief Everything a set of codes takes to the server. */
    struct Made {
        QJsonArray wraps;      ///< kSlots of {salt, blob}, in the codes' order.
        QJsonObject keyring;   ///< {version, blob}.
        bool ok = false;
    };

    /** @brief The account keys and identity a keyring wrap held. */
    struct Restored {
        AccountKeys::Keys keys;
        std::optional<DmIdentityService::Identity> identity;
        QJsonObject gate;   ///< Who wrote to the sync log (SyncGate::seedJson()); empty when it held none.

        void wipe();
    };

    /**
     * @brief A slot's key-encryption key.
     * @param code The code, as typed or as made.
     * @param salt kSaltBytes.
     * @return kKeyBytes; empty for something that is not a code or a salt of the wrong size.
     * @throws std::runtime_error if Argon2id fails (out of memory).
     */
    QByteArray kek(const QString& code, const QByteArray& salt);

    /** @return AD_ck of one slot. */
    QByteArray ckAssociatedData(const QByteArray& serverKey, const QString& userId, int slot);

    /** @return K_ring; empty for a CK of the wrong size. */
    QByteArray ringKey(const QByteArray& ck);

    /** @return AD_ring of one version. */
    QByteArray ringAssociatedData(const QByteArray& serverKey, const QString& userId, quint32 version);

    /**
     * @brief Wraps CK under one code for one slot, with a fresh salt.
     * @return The wrap; nothing for a malformed code, CK or slot.
     * @throws std::runtime_error if Argon2id fails.
     */
    std::optional<Wrap> wrapCk(const QString& code, int slot, const QByteArray& ck,
                               const QByteArray& serverKey, const QString& userId);

    /**
     * @brief Opens a slot's wrap with its code.
     * @return CK (wipe it); nothing for another code, slot, server or account, or a damaged wrap.
     * @throws std::runtime_error if Argon2id fails.
     */
    std::optional<QByteArray> openCk(const QString& code, const Wrap& wrap, int slot,
                                     const QByteArray& serverKey, const QString& userId);

    /** @return The keyring wrap's blob; empty for a CK of the wrong size, an empty plaintext or one too large. */
    QByteArray sealKeyring(const QByteArray& ck, const QByteArray& plain, quint32 version,
                           const QByteArray& serverKey, const QString& userId);

    /** @return The keyring's plaintext (wipe it); nothing when it does not open under that CK and version. */
    std::optional<QByteArray> openKeyring(const QByteArray& ck, const QByteArray& blob, quint32 version,
                                          const QByteArray& serverKey, const QString& userId);

    /**
     * @brief The keyring wrap's plaintext: the keys with their ring (no unacked), the identity, and who
     *        wrote to the sync log (so a device recovering after a removal takes the removed one's rows).
     * @param identity The DM identity; nullptr leaves "ident" out.
     * @param gate SyncGate::seedJson(); empty leaves "gate" out.
     * @note Holds every key in the clear: wipe it.
     */
    QByteArray keyringPlaintext(const AccountKeys::Keys& keys, const DmIdentityService::Identity* identity,
                                const QJsonObject& gate = QJsonObject());

    /** @return What a keyring plaintext holds; nothing when its keys do not read. An identity that does not read is left out. */
    std::optional<Restored> parseKeyringPlaintext(const QByteArray& plain);

    /**
     * @brief Every wrap of a set of codes, and the keyring wrap. Argon2id per code: on a worker.
     * @param codes kSlots codes, in the order their verifiers go.
     * @return ok false when a code, the material or a seal is off.
     */
    Made makeAll(const QStringList& codes, const Material& material);

    /**
     * @brief The server's id of a set of codes (CODE_WRAPS_SET setId): which set a CODE_WRAPS_SET is for.
     *
     * As the server makes it from what it keeps of each verifier ("b2:" and
     * the hex of BLAKE2b-256 over the verifier's 32 bytes): BLAKE2b-256 (no
     * key) over "SynapSYS/codes/set/v1", a zero byte, then each of those
     * followed by a newline, in slot order.
     *
     * @param verifiers The verifiers sent, in order: 64 lower-case hex characters each.
     * @return 32 bytes; empty when a verifier is off or there are none.
     */
    QByteArray setIdOf(const QStringList& verifiers);

}
