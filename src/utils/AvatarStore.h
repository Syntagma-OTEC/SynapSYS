/**
 * @file AvatarStore.h
 * @brief On-disk, content-addressed store of avatar images.
 * @author SashexSRB
 *
 * The roster used to carry every user's base64 avatar to every client on every
 * presence change. It now carries a SHA-256 of the image instead, and this is
 * where the images themselves live: named by that hash, kept between runs, so
 * a picture crosses the network once per client rather than once per
 * connect, disconnect, ban or profile edit for as long as the client is up.
 *
 * Content addressing is what makes it safe to keep forever and safe to share
 * between accounts and servers: the file name *is* the checksum, so a file
 * that does not hash to its own name is discarded rather than displayed.
 * It is also what fixes the old cache's rename wart - the key is the picture,
 * not the person, so renaming a user orphans nothing.
 *
 * Nothing here is secret. Every hash the client asks about came from a roster
 * every logged-in user receives, so unlike the DM stores this is deliberately
 * not sealed under the account's master key (see LocalVault.h).
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>

namespace synapsys::utils {

    class AvatarStore {
    public:
        static AvatarStore& instance();

        /**
         * @brief The base64 image named by @p hash, or empty if it is not held.
         *
         * Reads through to disk on the first miss for a hash and remembers the
         * answer - including the negative one, so a hash the server never
         * answers for costs one stat() and not one per repaint.
         */
        QString get(const QString& hash);

        /**
         * @brief Records @p base64 under @p hash.
         *
         * Verifies before writing: a payload that does not hash to @p hash is
         * dropped. That is not a defence against the server, which chose the
         * hash in the first place, but it keeps a corrupted transfer from
         * being written to disk and served as genuine for the rest of time.
         *
         * @return false if the content did not match the name.
         */
        bool put(const QString& hash, const QString& base64);

        /**
         * @brief Hashes out of @p wanted that this store cannot answer.
         *
         * What the caller has to ask the server for.
         */
        QSet<QString> missing(const QSet<QString>& wanted);

    private:
        AvatarStore() = default;

        /** @brief Creates the directory on first use and prunes it to budget. */
        QString directory();

        /**
         * @brief Deletes the oldest files once the directory exceeds kMaxBytes.
         *
         * Runs once per session. An avatar is at most a 256x256 PNG, so the
         * budget holds on the order of a thousand of them - far more than any
         * one server has users, and the cost of being wrong is one refetch.
         */
        void pruneToBudget(const QString& dir);

        static constexpr qint64 kMaxBytes = 64 * 1024 * 1024;

        QHash<QString, QString> memory_;
        QSet<QString>           knownAbsent_;
        QString                 dir_;
        bool                    pruned_ = false;
    };

}
