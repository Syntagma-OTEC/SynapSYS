/**
 * @file AttachmentCrypto.h
 * @brief Encrypts one attachment under a key of its own.
 * @author SashexSRB
 *
 * XChaCha20-Poly1305 with a fresh random key per file. The blob that travels
 * and is stored is the nonce followed by the sealed bytes; the key goes only
 * into the message that names the file, which is encrypted in turn. So the
 * server, or anyone holding a copy of its file store, has bytes and nothing
 * to open them with, and a blob swapped for another fails to open.
 */

#pragma once

#include <QByteArray>

namespace synapsys::crypto {

    /**
     * @class AttachmentCrypto
     * @brief Seals and opens attachment blobs.
     */
    class AttachmentCrypto {
    public:
        /**
         * @struct Sealed
         * @brief A file ready to upload.
         */
        struct Sealed {
            QByteArray key;  ///< 32 random bytes; goes into the message, nowhere else.
            QByteArray blob; ///< Nonce, then the sealed file.
        };

        /** @brief Bytes a blob adds to the file it holds. */
        static constexpr int kOverhead = 24 + 16;

        /**
         * @brief Seals a file under a new key.
         * @param plain The file.
         * @return The key and the blob.
         */
        static Sealed seal(const QByteArray& plain);

        /**
         * @brief Opens a blob.
         * @param blob Nonce, then the sealed file.
         * @param key The key from the message.
         * @return The file, empty if the key is wrong or the blob was altered.
         */
        static QByteArray open(const QByteArray& blob, const QByteArray& key);
    };

}
