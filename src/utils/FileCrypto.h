/**
 * @file FileCrypto.h
 * @brief Encrypts files and videos under a key of their own, in segments.
 * @author SashexSRB
 *
 * The same idea as AttachmentCrypto, a fresh random key per file that only
 * the message naming it carries, for files too large to seal in one piece.
 * The file is cut into 64 KiB segments, each sealed with XChaCha20-Poly1305
 * on its own:
 *
 *     blob    = prefix (16 random bytes) || segment 0 || segment 1 || ...
 *     segment = seal(key, nonce = prefix || index as 8 bytes little-endian,
 *                    ad = "SynapSYS file v1" || last)
 *
 * The index in the nonce means segments cannot be swapped or repeated; the
 * last flag in the associated data means a blob cut short at a segment's
 * edge does not open as a shorter file, since only the real last segment
 * carries it. Every segment opens by itself, which is what lets a video be
 * played, and sought through, straight from the sealed file: nothing
 * decrypted is ever written to disk for it.
 *
 * Nothing here holds a whole file. Sealing and opening stream from one
 * device to another, and SealedFileReader reads a sealed file as though it
 * were the plain one.
 */

#pragma once

#include <QByteArray>
#include <QFile>
#include <QIODevice>
#include <QString>

#include <functional>

namespace synapsys::crypto {

    /**
     * @class FileCrypto
     * @brief Seals and opens file blobs, a segment at a time.
     */
    class FileCrypto {
    public:
        /** @brief Plain bytes per segment; the last may be shorter. */
        static constexpr int kSegmentBytes = 64 * 1024;

        /** @brief The random bytes at the front of a blob, which begin every segment's nonce. */
        static constexpr int kPrefixBytes = 16;

        /** @brief What sealing adds to each segment. */
        static constexpr int kTagBytes = 16;

        /** @brief Length of a key. */
        static constexpr int kKeyBytes = 32;

        /**
         * @brief Told how far a seal or an open has got.
         * @return false to stop it.
         */
        using Progress = std::function<bool(qint64 done, qint64 total)>;

        /** @return A new random key. */
        static QByteArray newKey();

        /**
         * @brief How large a file's blob is.
         * @param plainSize The file's size.
         * @return The blob's size.
         */
        static qint64 sealedSize(qint64 plainSize);

        /**
         * @brief How large the file in a blob is.
         * @param sealedSize The blob's size.
         * @return The file's size, or -1 if no file seals to a blob that size.
         */
        static qint64 plainSize(qint64 sealedSize);

        /**
         * @brief Seals a file.
         * @param in Where the file is read from, from its current position.
         * @param plainSize How much of it to read.
         * @param out Where the blob is written.
         * @param key The file's key.
         * @param progress Told as segments are written; may be empty.
         * @return false if reading, writing or the progress callback stopped it.
         */
        static bool seal(QIODevice& in, qint64 plainSize, QIODevice& out, const QByteArray& key,
                         const Progress& progress = {});

        /**
         * @brief Opens a blob.
         *
         * What has been written when it fails is not the file and should be
         * thrown away: it stops at the first segment that does not open.
         *
         * @param in The blob, read from the start to its end.
         * @param out Where the file is written.
         * @param key The file's key.
         * @param progress Told as segments are written; may be empty.
         * @return false if the key is wrong, the blob was altered or cut, or writing failed.
         */
        static bool open(QIODevice& in, QIODevice& out, const QByteArray& key, const Progress& progress = {});

        /**
         * @brief Opens one segment.
         * @param sealed The segment as it is in the blob.
         * @param prefix The blob's prefix.
         * @param index Which segment it is.
         * @param last Whether it is the blob's last.
         * @param key The file's key.
         * @param plain Set to what it holds.
         * @return false if it does not open.
         */
        static bool openSegment(const QByteArray& sealed, const QByteArray& prefix, quint64 index, bool last,
                                const QByteArray& key, QByteArray& plain);

        /**
         * @brief How many segments a file of a size is cut into.
         * @param plainSize The file's size.
         * @return At least one: an empty file is one empty segment.
         */
        static qint64 segmentCount(qint64 plainSize);
    };

    /**
     * @class SealedFileReader
     * @brief Reads a sealed file on disk as the plain file it holds.
     *
     * Random access and read-only: a read decrypts the segments it touches,
     * keeping the last one, so a player reading forward opens each segment
     * once. The first segment that does not open ends reading with an error;
     * nothing unauthenticated is ever handed out.
     */
    class SealedFileReader : public QIODevice {
        Q_OBJECT
    public:
        /**
         * @brief Sets the reader up; nothing is read until it is opened.
         * @param path The sealed file.
         * @param key Its key.
         * @param parent Owner.
         */
        SealedFileReader(const QString& path, const QByteArray& key, QObject* parent = nullptr);

        /**
         * @brief Opens the file for reading, checking its size and its last segment.
         * @param mode Must be ReadOnly.
         * @return false if it cannot be read or is not a sealed file under this key.
         */
        bool open(OpenMode mode) override;

        /** @brief Closes the file. */
        void close() override;

        /** @return false: it can be read anywhere. */
        bool isSequential() const override { return false; }

        /** @return The plain file's size. */
        qint64 size() const override { return plainSize_; }

        /**
         * @param pos Where in the plain file to read next.
         * @return false past the end.
         */
        bool seek(qint64 pos) override;

    protected:
        /** @brief Decrypts what the read asks for. */
        qint64 readData(char* data, qint64 maxSize) override;

        /** @brief Refused: the reader never writes. */
        qint64 writeData(const char* data, qint64 maxSize) override;

    private:
        /**
         * @brief Makes one segment the current one.
         * @param index Which.
         * @return false if it could not be read or did not open.
         */
        bool load(qint64 index);

        QFile      file_;
        QByteArray key_;
        QByteArray prefix_;
        qint64     plainSize_ = 0;
        qint64     segments_ = 0;
        qint64     loaded_ = -1;   ///< The segment in plain_, -1 for none.
        QByteArray plain_;
    };

}
