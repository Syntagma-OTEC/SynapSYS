/**
 * @file SyncCrypto.h
 * @brief Keys, seal and tag of the account's sync log entries (linked devices, 17d-2).
 * @author SashexSRB
 *
 * Every key comes from the account's sync key SK (AccountKeys.h) of the
 * entry's version (skv), as BLAKE2b-256 keyed by SK over a label:
 *
 *   K_seal = BLAKE2b-256(key = SK, "SynapSYS/sync/seal/v1")
 *   K_tag  = BLAKE2b-256(key = SK, "SynapSYS/sync/tag/v1")
 *   K_peer = BLAKE2b-256(key = SK, "SynapSYS/sync/peer/v1" || framed(low id) || framed(high id)
 *                                  || framed(low id's nonce) || framed(high id's nonce))
 *
 * (framed = 4-byte big-endian length, then the bytes, as SecureProtocol.h's
 * appendFramed(); low/high = the two device ids in byte order.)
 *
 * A sealed entry is nonce (24 random bytes) || XChaCha20-Poly1305 over the
 * padded plaintext, with
 *
 *   AD = "SynapSYS/sync/entry/v1" || framed(serverKey) || framed(userId)
 *        || framed(skv, 4 bytes big-endian) || framed(tag) || framed(kind, 1 byte)
 *
 * so the server cannot move an entry to another account, server, key version,
 * tag or kind without it failing to open.
 *
 * Padding: the plaintext is padded inside the seal (ISO/IEC 7816-4, as
 * sodium_pad(): 0x80, then zeros) to the smallest bucket B of 256 B, 1 KiB,
 * 4 KiB, 16 KiB, 64 KiB, 256 KiB, 1 MiB with size + 1 <= B. So a
 * plaintext holds at most B - 1 bytes (1 MiB - 1 in all), and a sealed blob is
 * exactly
 *
 *   size(blob) = B + 24 (nonce) + 16 (Poly1305 tag) = B + 40
 *
 * which is what the server checks (isSealedSize()).
 *
 * The tag is BLAKE2b-256 keyed by K_tag over the item key (UTF-8), e.g.
 * "read:dm:42" or "msg:42:<messageId>": equal tags tell the server two entries
 * are of one item, and nothing else.
 */

#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include <array>
#include <optional>

namespace synapsys::network {

    /**
     * @class SyncCrypto
     * @brief KDFs, seal/open, tag and padding buckets of the sync log; stateless.
     */
    class SyncCrypto {
    public:
        /** @brief Size of every key and hash, in bytes. */
        static constexpr int kKeyBytes = 32;

        /** @brief Size of the tag, in bytes. */
        static constexpr int kTagBytes = 32;

        /** @brief The random nonce in front of a sealed blob. */
        static constexpr int kNonceBytes = 24;

        /** @brief The Poly1305 tag after the ciphertext. */
        static constexpr int kMacBytes = 16;

        /** @brief What a seal adds to the padded plaintext: nonce and Poly1305 tag. */
        static constexpr int kOverheadBytes = kNonceBytes + kMacBytes;

        /**
         * @brief The padding buckets, smallest first.
         *
         * Up to 1 MiB, so an append of entries in base64 stays inside the 4 MiB
         * the server lets any request declare.
         */
        static constexpr std::array<int, 7> kBuckets = {
            256, 1024, 4 * 1024, 16 * 1024, 64 * 1024, 256 * 1024, 1024 * 1024
        };

        /** @brief Largest plaintext: the largest bucket less the padding marker. */
        static constexpr int kMaxPlainBytes = 1024 * 1024 - 1;

        /** @brief What an entry is, as the server row's kind (u8). */
        enum class Kind : quint8 {
            Item = 1,          ///< Settings and state; always logged; may repeat.
            Message = 2,       ///< Kept conversations' messages; only while the switch is on.
            SnapshotPage = 3,  ///< A compaction page (SyncSnapshot).
            Tombstone = 4      ///< A deletion only.
        };

        /** @return Whether @p kind is one of the four kinds. */
        static bool isKind(int kind);

        /**
         * @struct Envelope
         * @brief What the seal binds besides the plaintext: the server-visible fields of the row.
         */
        struct Envelope {
            QByteArray serverKey;        ///< The pinned identity key of the account's server.
            QString userId;              ///< The account, as its decimal id.
            quint32 skv = 0;             ///< The version of the SK that seals it (AccountKeys version).
            QByteArray tag;              ///< tag() of the item key, 32 bytes.
            Kind kind = Kind::Item;      ///< The row's kind.
        };

        /** @return K_seal of @p sk; empty when @p sk is not 32 bytes. */
        static QByteArray sealKey(const QByteArray& sk);

        /** @return K_tag of @p sk; empty when @p sk is not 32 bytes. */
        static QByteArray tagKey(const QByteArray& sk);

        /**
         * @brief K_peer of a catch-up pair (SyncPeer); the order of the two devices does not matter.
         * @param deviceA One device's id; @p nonceA is its nonce.
         * @param deviceB The other's; @p nonceB is its nonce.
         * @return 32 bytes; empty when @p sk is not 32 bytes or both ids are the same.
         */
        static QByteArray peerKey(const QByteArray& sk, const QString& deviceA, const QByteArray& nonceA,
                                  const QString& deviceB, const QByteArray& nonceB);

        /**
         * @brief The key the pair's hello messages are sealed with: BLAKE2b-256(key = SK,
         *        "SynapSYS/sync/peer/auth/v1" || framed(low id) || framed(high id)).
         * @return 32 bytes; empty when @p sk is not 32 bytes or both ids are the same.
         */
        static QByteArray peerAuthKey(const QByteArray& sk, const QString& deviceA, const QString& deviceB);

        /**
         * @brief The tag of an item key.
         * @param tagKey tagKey() of the SK.
         * @return 32 bytes; empty when @p tagKey is not 32 bytes or @p itemKey is empty.
         */
        static QByteArray tag(const QByteArray& tagKey, const QString& itemKey);

        /** @return The associated data of @p env, as the header describes it. */
        static QByteArray associatedData(const Envelope& env);

        /**
         * @brief The bucket a plaintext of @p plainBytes is padded to.
         * @return The smallest bucket B with plainBytes + 1 <= B; 0 when it is negative or over kMaxPlainBytes.
         */
        static int bucketFor(qint64 plainBytes);

        /** @return The size of the sealed blob of a plaintext of @p plainBytes (bucket + 40); 0 when too large. */
        static qint64 sealedSize(qint64 plainBytes);

        /** @return Whether @p blobBytes is a bucket plus kOverheadBytes, the only sizes a seal produces. */
        static bool isSealedSize(qint64 blobBytes);

        /**
         * @brief Seals one entry (or snapshot page).
         * @param sk The SK of version @p env.skv.
         * @param env What the seal binds.
         * @param plain The plaintext (an entry's compact JSON), at most kMaxPlainBytes.
         * @return nonce || ciphertext, bucket + 40 bytes; empty when a key, the tag or the size is off.
         */
        static QByteArray seal(const QByteArray& sk, const Envelope& env, const QByteArray& plain);

        /**
         * @brief Opens a sealed entry.
         * @return The plaintext without its padding; nothing when the size is not a sealed size, the
         *         key or any bound field is wrong, the blob was changed, or the padding is malformed.
         */
        static std::optional<QByteArray> open(const QByteArray& sk, const Envelope& env, const QByteArray& blob);

        /** @return BLAKE2b-256 keyed by @p key over @p message; empty when @p key is not 32 bytes. */
        static QByteArray keyedHash(const QByteArray& key, const QByteArray& message);

        /** @return Unkeyed BLAKE2b-256 of @p bytes. */
        static QByteArray hash(const QByteArray& bytes);
    };

}
