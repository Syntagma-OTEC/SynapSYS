/**
 * @file AvatarStore.h
 * @brief On-disk, content-addressed store of avatar images.
 * @author SashexSRB
 *
 * The roster carries a SHA-256 of each avatar rather than the image, and this
 * is where the images themselves live: named by that hash, kept between runs,
 * so a picture crosses the network once per client rather than once per
 * connect, disconnect, ban or profile edit for as long as the client is up.
 *
 * Content addressing is what makes it safe to keep forever and safe to share
 * between accounts and servers: the file name *is* the checksum, so a file
 * that does not hash to its own name is discarded rather than displayed. The
 * key is the picture, not the person, so renaming a user orphans nothing.
 *
 * Nothing here is secret. Every hash the client asks about came from a roster
 * every logged-in user receives, so unlike the DM stores this is deliberately
 * not sealed under the account's master key (see LocalVault.h).
 */

#pragma once

#include <QByteArray>
#include <QCache>
#include <QSet>
#include <QString>

namespace synapsys::utils {

    /**
     * @class AvatarStore
     * @brief Holds avatar images on disk, named by the hash of their contents.
     */
    class AvatarStore {
    public:
        /**
         * @brief The process-wide store.
         * @return The single instance.
         */
        static AvatarStore& instance();

        /**
         * @brief The base64 image named by a hash.
         *
         * Remembers negative answers too, so a hash the server never answers
         * for costs one stat() rather than one per repaint.
         *
         * @param hash The image's content hash.
         * @return The base64 image, or empty if it is not held.
         */
        QString get(const QString& hash);

        /**
         * @brief Whether an image is held under a hash, without reading it.
         *
         * For the roster, which only needs to know what to ask the server
         * for: a picture or banner already on disk is not read and hashed
         * just to find out that it is there. get() still verifies it when
         * it is shown.
         *
         * @param hash The image's content hash.
         * @return true if it is in memory or on disk.
         */
        bool holds(const QString& hash);

        /**
         * @brief Records an image under its hash.
         *
         * Verifies the content against the name before writing, so a corrupted
         * transfer is not stored and served as genuine from then on, and
         * refuses anything larger than the server lets anyone upload.
         *
         * @param hash The image's content hash.
         * @param base64 The image to store.
         * @return false if the content did not match the name, or is too large.
         */
        bool put(const QString& hash, const QString& base64);

        /**
         * @brief Deletes every picture on disk and forgets what was held, as an Apoptosis Code calls for.
         *
         * They are anyone's to fetch again; what this device saw is not left behind.
         */
        void eraseAll();

        /**
         * @brief The largest image taken, as base64.
         *
         * An animated banner's limit on the server (2 MiB of GIF), the largest
         * of the pictures that come through here; still ones are far smaller.
         */
        static constexpr qsizetype kMaxEntryBase64 = (2 * 1024 * 1024 + 2) / 3 * 4;

        /**
         * @brief Which of these hashes this store cannot answer.
         * @param wanted The hashes the caller needs images for.
         * @return The subset that has to be requested from the server.
         */
        QSet<QString> missing(const QSet<QString>& wanted);

    private:
        /** @brief Private: the store is reached through instance(). */
        AvatarStore() = default;

        /**
         * @brief Creates the directory on first use and prunes it to budget.
         * @return Absolute path to the avatar directory.
         */
        QString directory();

        /**
         * @brief Deletes the oldest files once the directory exceeds kMaxBytes.
         *
         * Runs on first use and again whenever a write takes the running total
         * over the budget; the cost of pruning something still wanted is one
         * refetch.
         *
         * @param dir The directory to prune.
         */
        void pruneToBudget(const QString& dir);

        /**
         * @brief Notes a hash as not held, within kMaxKnownAbsent.
         * @param hash The hash.
         */
        void rememberAbsent(const QString& hash);

        /**
         * @brief Notes a hash as on disk, within kMaxKnownAbsent.
         * @param hash The hash.
         */
        void rememberPresent(const QString& hash);

        /** @brief Disk budget for the whole directory, in bytes. */
        static constexpr qint64 kMaxBytes = 64 * 1024 * 1024;

        /** @brief Memory budget for images held after reading, in base64 characters. */
        static constexpr qsizetype kMaxMemoryChars = 32 * 1024 * 1024;

        /** @brief Most hashes remembered as absent before the list starts over. */
        static constexpr qsizetype kMaxKnownAbsent = 8192;

        /** @brief Images already read this session, by hash; the least recently used go first. */
        QCache<QString, QString> memory_{kMaxMemoryChars};

        /** @brief Hashes known not to be on disk, so they are not restatted. */
        QSet<QString>           knownAbsent_;

        /** @brief Hashes seen on disk, so holds() asks the file system once; see rememberPresent(). */
        QSet<QString>           knownPresent_;

        /** @brief What the directory holds, in bytes, as of the last prune and every write since. */
        qint64                  diskBytes_ = 0;

        /** @brief The avatar directory, resolved on first use. */
        QString                 dir_;

        /** @brief Whether pruneToBudget() has already run this session. */
        bool                    pruned_ = false;
    };

}
