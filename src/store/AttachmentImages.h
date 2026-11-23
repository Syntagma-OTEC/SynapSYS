/**
 * @file AttachmentImages.h
 * @brief Where the images in messages come from when they are drawn.
 * @author SashexSRB
 *
 * An image is asked for at the size it is drawn at, and what comes back is
 * either ready or a promise: the first ask starts the work, which happens off
 * the UI thread, and changed() says when to ask again.
 *
 * On disk, a file is kept exactly as it travelled: sealed, under a key that is
 * only in the message. For a channel that makes a cache, pruned by age; its
 * files can always be fetched again. For a DM it is the only copy there will
 * ever be, the server deletes its own once this client has it, so those live
 * apart, per account, and go only when their message does. A DM in an
 * ephemeral conversation is never written down, the same as its text.
 *
 * Received bytes are decoded as the type the message names and nothing else,
 * through ImagePrep, and an animation plays only while it is on screen.
 *
 * An id names a sealed file, and only one key opens it. Anyone can write a
 * token naming an id with another key, so once a key has opened an id's file,
 * that id is that key's: a token with another one is a failure of its own, and
 * never displaces the file, its key, or the copy on disk. A stored file is
 * never deleted because a key failed to open it; a fresh copy from the server
 * that opens takes its place instead.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QByteArray>
#include <QCache>
#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QSize>
#include <QString>
#include <QTimer>

class QBuffer;
class QMovie;

namespace synapsys::network { class AttachmentTransfer; }

namespace synapsys::utils {

    /**
     * @class AttachmentImages
     * @brief Loads, caches and animates message images.
     */
    class AttachmentImages : public QObject {
        Q_OBJECT

    public:
        using Attachment = MessageMarkup::Attachment;

        /** @brief How far along an image is. */
        enum class State { Loading, Ready, Failed };

        /**
         * @struct Frame
         * @brief What to draw for an image right now.
         */
        struct Frame {
            State   state = State::Loading; ///< Whether there is a picture yet.
            QPixmap pixmap;                 ///< The picture, when ready, at the size asked for.
        };

        /**
         * @brief The process-wide instance.
         * @return It.
         */
        static AttachmentImages& instance();

        /**
         * @brief Connects the network side; null while logged out.
         * @param transfer Where files are fetched from.
         */
        void setTransfer(network::AttachmentTransfer* transfer);

        /**
         * @brief Names the account whose DM files are on this machine.
         * @param accountId The local account; empty while logged out.
         */
        void setDmAccount(const QString& accountId);

        /**
         * @brief What to draw for an image, starting to load it if need be.
         * @param a The image.
         * @param size The size it is drawn at, in logical pixels.
         * @param dm Whether it is in a DM, which decides where it is kept.
         * @param still Its first frame only, as a thumbnail wants: an animation is never started for it.
         * @return The frame.
         */
        Frame frameFor(const Attachment& a, const QSize& size, bool dm, bool still = false);

        /**
         * @brief The whole file, for viewing at full size or saving.
         * @param a The image.
         * @return The decrypted file, empty if it is not here yet; it is then being loaded.
         */
        QByteArray fileFor(const Attachment& a);

        /**
         * @brief Whether an image plays in the list, once that is known.
         * @param a The image.
         * @return true for a known animation small enough to play there.
         */
        bool isAnimated(const Attachment& a) const { return !foreignKey(a) && animated_.value(a.id, false); }

        /**
         * @brief Whether an image could not be had.
         * @param a The image.
         * @return true once loading it has failed.
         */
        bool hasFailed(const Attachment& a) const { return foreignKey(a) || failed_.contains(slotOf(a)); }

        /** @return Whether an image failed only because its hub's host is away (17g-6b): it loads when the host is back. */
        bool waitsForHost(const Attachment& a) const { return hostAway_.contains(slotOf(a)); }

        /**
         * @brief Records a file this client has just sent, so it is never fetched back.
         * @param a The image, as its message names it.
         * @param blob The sealed file, as uploaded.
         * @param file The file itself.
         * @param dm Whether it went to a DM.
         * @param persist For a DM, whether the conversation is kept.
         */
        void addOwn(const Attachment& a, const QByteArray& blob, const QByteArray& file, bool dm, bool persist);

        /**
         * @brief Ids that are personal notes' pictures: kept in noteFilesDir(), never asked of a server.
         *
         * Forgotten with clear(), as the notes are locked with the session.
         */
        void markNoteIds(const QStringList& ids) { for (const QString& id : ids) noteIds_.insert(id); }

        /**
         * @brief Fetches a DM file now, whether or not anyone is looking, and keeps it.
         *
         * The server holds it only until this client has it, so it is
         * collected as soon as its message arrives.
         *
         * @param a The image.
         * @param persist false for an ephemeral conversation: memory only.
         */
        void collect(const Attachment& a, bool persist);

        /**
         * @brief Deletes this machine's copies of a DM message's images.
         * @param attachments The images.
         * @param release Also have the server drop its copies, for a sender
         *        taking a message back before it was collected.
         */
        void forget(const QVector<Attachment>& attachments, bool release = false);

        /** @brief Drops everything held in memory, as at logout. */
        void clear();

        /**
         * @brief Where a channel's (or a hub's) image is kept on disk, sealed as it travelled, when it is there.
         * @param id The image.
         * @return The path; empty when no copy is kept here.
         */
        QString cachedPath(const QString& id) const;

        /** @brief Lets images that failed for want of a connection try again. */
        void retryTransient();

    signals:
        /**
         * @brief An image has something new to show.
         * @param attachmentId The image.
         */
        void changed(const QString& attachmentId);

    private:
        AttachmentImages();

        /** @brief An animation that is playing. */
        struct Movie {
            QMovie*  movie = nullptr;
            QBuffer* buffer = nullptr;
            QByteArray bytes;       ///< What the buffer reads from.
            QSize    size;          ///< Logical size it is drawn at.
            qint64   lastShownMs = 0;
            qint64   cost = 0;      ///< Its share of movieBytes_.
        };

        /** @brief Where a file sits on disk, whether or not it exists. */
        QString pathFor(const QString& id, bool dm) const;

        /**
         * @brief An image as one id and one key, which is what can fail or load.
         * @param a The image.
         * @return A key for failed_ and loading_.
         */
        static QString slotOf(const Attachment& a);

        /**
         * @brief Whether a token names an id another key has already opened.
         * @param a The image, as one message names it.
         * @return true if the id is known to open with a different key.
         */
        bool foreignKey(const Attachment& a) const;

        /**
         * @brief Records a failure for one id and key.
         * @param a The image.
         * @param permanent false when it may come right once connected again.
         */
        void fail(const Attachment& a, bool permanent);

        /** @brief Stops one animation and lets its memory go. */
        void dropMovie(QHash<QString, Movie>::iterator it);

        /** @brief Starts loading a file: from memory, disk or the server. */
        void load(const Attachment& a);

        /**
         * @brief Opens a sealed file off the UI thread and keeps it, writing it where it belongs.
         *
         * A file from disk that does not open is left where it is and fetched
         * again; it may be the right file under a token with the wrong key.
         */
        void open(const Attachment& a, const QByteArray& blob, bool fromServer);

        /** @brief Scales a file to a size off the UI thread. */
        void decode(const Attachment& a, const QSize& size);

        /** @brief Plays an animation at a size. */
        Movie& startMovie(const Attachment& a, const QSize& size);

        /** @brief Stops animations nobody has drawn lately. */
        void sweepMovies();

        void onFetched(const QString& id, const QByteArray& blob);
        void onFetchFailed(const QString& id, const QString& error);
        void pruneCache();

        network::AttachmentTransfer* transfer_ = nullptr;
        QString dmAccount_;

        QCache<QString, QByteArray> files_;          ///< Decrypted files by id, cost in KiB.
        QCache<QString, QPixmap> pixmaps_;            ///< Scaled pictures by id and size, cost in KiB.
        QHash<QString, QByteArray> verifiedKey_;      ///< The key each id's file opened with.
        QMultiHash<QString, Attachment> waiting_;     ///< Descriptors waiting on the server, by id.
        QHash<QString, bool> animated_;               ///< Whether each loaded file animates in the list.
        QHash<QString, bool> failed_;                 ///< Failed slots; true when it will not come right.
        QSet<QString> hostAway_;                      ///< Failed slots whose hub's host was away (HOST_OFFLINE).
        QSet<QString> loading_;                       ///< Slots being read, opened or fetched.
        QSet<QString> decoding_;                      ///< Picture keys being scaled.
        QSet<QString> dmIds_;                         ///< Ids that belong to DMs.
        QSet<QString> noteIds_;                       ///< Ids that belong to personal notes; see markNoteIds().
        QSet<QString> ephemeralIds_;                  ///< DM ids never to be written down.
        QHash<QString, Movie> movies_;                ///< Playing animations by id.
        qint64 movieBytes_ = 0;                       ///< What the playing animations hold, as movieCost() counts it.
        QTimer sweep_;
        int writesSincePrune_ = 0;
    };

}
