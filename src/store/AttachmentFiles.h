/**
 * @file AttachmentFiles.h
 * @brief Where the files and videos in messages are kept, fetched and saved from.
 * @author SashexSRB
 *
 * AttachmentImages' counterpart for what is not shown as a picture. A file
 * is kept on disk exactly as it travelled, sealed under a key that is only
 * in its message, and is only ever decrypted to be saved where the user
 * chooses, or read segment by segment for a player: nothing decrypted is
 * written anywhere else.
 *
 * Where it is kept follows the images. A channel's files are a cache, fetched
 * when first wanted, pruned by age, and can always be fetched again. A DM's
 * are collected as soon as their message arrives, since the server deletes
 * its copy once this client has one, and live per account until their
 * message goes. In an ephemeral conversation they go into a folder emptied
 * at every login and logout: sealed under keys that exist only in memory,
 * what is left there after that is noise.
 *
 * As with the images, an id is one sealed file and only one key opens it.
 * State is kept per id and key, a download is checked segment by segment
 * against each key waiting for it, and once a key has opened an id's file a
 * token with another key gets nothing of it: not its status, not a reader,
 * and not the power to delete it.
 */

#pragma once

#include "src/content/MessageMarkup.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

class QIODevice;

namespace synapsys::network { class AttachmentTransfer; }

namespace synapsys::utils {

    /**
     * @class AttachmentFiles
     * @brief Fetches, keeps, saves and opens file and video attachments.
     */
    class AttachmentFiles : public QObject {
        Q_OBJECT

    public:
        using File = MessageMarkup::FileAttachment;

        /** @brief Where a file is. */
        enum class State {
            Remote,  ///< Only on the server; nothing asked for it yet.
            Loading, ///< Being fetched.
            Ready,   ///< Here, sealed, ready to save or play.
            Failed   ///< Could not be had.
        };

        /**
         * @struct Status
         * @brief What a card shows about a file.
         */
        struct Status {
            State   state = State::Remote;
            qint64  received = 0;    ///< While loading: bytes so far.
            qint64  total = 0;       ///< While loading: bytes in all.
            bool    saving = false;  ///< Being decrypted to where it was saved.
            QString savedPath;       ///< Where it was last saved to in this session; empty if not.
        };

        /** @return The process-wide instance. */
        static AttachmentFiles& instance();

        /**
         * @brief Marks a saved file as come from the internet, as a browser marks a download.
         *
         * On Windows the Zone.Identifier stream, so the system asks before
         * running it and opens a document from it in protected view; on macOS
         * the quarantine flag. Nothing to do elsewhere, nothing lost if it fails.
         *
         * @param path The file saved.
         */
        static void markFromInternet(const QString& path);

        /** @brief Largest DM file or picture collected without a click. */
        static constexpr qint64 kAutoCollectMaxBytes = 16LL * 1024 * 1024;

        /** @brief Most an account's DM folder holds of what was collected without a click. */
        static constexpr qint64 kAutoCollectBudget = 1024LL * 1024 * 1024;

        /**
         * @brief Whether a DM file or picture may be collected unasked, and if so counts it.
         *
         * No larger than kAutoCollectMaxBytes, and the account's DM folder
         * within kAutoCollectBudget with it. Past either, it waits on the
         * server until it is clicked.
         *
         * @param bytes Its size, as the message claims it.
         * @return true if it may; it is then counted against the budget.
         */
        bool mayCollectDm(qint64 bytes);

        /** @brief Has the DM folder counted afresh at the next mayCollectDm(): a fetch failed, or files went. */
        void recountDm() { dmDiskBytes_ = -1; }

        /**
         * @brief Connects the network side; null while logged out.
         * @param transfer Where files are fetched from.
         */
        void setTransfer(network::AttachmentTransfer* transfer);

        /**
         * @brief The largest file the server takes, as it said at login.
         *
         * Nobody can have sent a larger one through it, so a message that
         * claims one is not fetched.
         *
         * @param bytes The limit; 0 or less when the server named none.
         */
        void setServerMaxBytes(qint64 bytes);

        /** @brief The largest file fetched from any server, whatever it says. */
        static constexpr qint64 kHardMaxBytes = 2ll * 1024 * 1024 * 1024;

        /**
         * @brief Names the account whose DM files are on this machine.
         * @param accountId The local account; empty while logged out.
         */
        void setDmAccount(const QString& accountId);

        /**
         * @brief What is known about a file.
         * @param f The file.
         * @param dm Whether it is in a DM, which decides where it would be kept.
         * @return Its status; a file on disk from an earlier session is Ready.
         */
        Status statusFor(const File& f, bool dm);

        /**
         * @brief Starts fetching a file if it is not here already.
         * @param f The file.
         * @param dm Whether it is in a DM.
         */
        void fetch(const File& f, bool dm);

        /**
         * @brief Fetches a DM file now, whether or not anyone is looking, and keeps it.
         * @param f The file.
         * @param persist false for an ephemeral conversation.
         */
        void collect(const File& f, bool persist);

        /**
         * @brief Records a file this client has just sent, so it is never fetched back.
         * @param f The file, as its message names it.
         * @param sealedPath Where the sealed file that was uploaded is; it is moved.
         * @param dm Whether it went to a DM.
         * @param persist For a DM, whether the conversation is kept.
         */
        void addOwn(const File& f, const QString& sealedPath, bool dm, bool persist);

        /**
         * @brief Ids that are personal notes' files: kept in noteFilesDir(), never asked of a server.
         *
         * Forgotten with clear(), as the notes are locked with the session.
         */
        void markNoteIds(const QStringList& ids) { for (const QString& id : ids) noteIds_.insert(id); }

        /**
         * @brief Decrypts a file to where the user chose, fetching it first if need be.
         *
         * The file is written complete or not at all. saved() or saveFailed() follows.
         *
         * @param f The file.
         * @param dm Whether it is in a DM.
         * @param path Where to write it.
         */
        void saveAs(const File& f, bool dm, const QString& path);

        /**
         * @brief A reader of the decrypted file, for a player.
         * @param f The file; it must be Ready.
         * @param dm Whether it is in a DM.
         * @param parent Owner of the reader.
         * @return The reader, open; null if the file is not here or does not open.
         */
        QIODevice* openReader(const File& f, bool dm, QObject* parent);

        /**
         * @brief Deletes this machine's copies of a DM message's files.
         * @param files The files.
         * @param release Also have the server drop its copies, for a sender
         *        taking a message back before it was collected.
         */
        void forget(const QVector<File>& files, bool release = false);

        /** @brief Drops what is known, and the ephemeral files, as at logout. */
        void clear();

        /**
         * @brief Where a channel's (or a hub's) file is kept on disk, sealed as it travelled, when it is there.
         * @param id The file.
         * @return The path; empty when no copy is kept here.
         */
        QString cachedPath(const QString& id) const { return existing(id, false); }

        /** @return Whether a file failed only because its hub's host is away (17g-6b): it loads when the host is back. */
        bool waitsForHost(const File& f) const { return hostAway_.contains(slotOf(f)); }

        /** @brief Lets files that failed for want of a connection try again. */
        void retryTransient();

        /**
         * @brief Where a sealed file on its way out is written before it is uploaded.
         * @return A new path in a folder emptied at every start.
         */
        static QString outgoingPath();

        /**
         * @brief The most a blob may be for a file of a size, allowing for how it is sealed.
         * @param fileBytes The file's size.
         * @return Bytes.
         */
        static qint64 maxBlobBytes(qint64 fileBytes);

    signals:
        /**
         * @brief Something about a file changed: it arrived, failed, moved on, or was saved.
         * @param attachmentId The file.
         */
        void changed(const QString& attachmentId);

        /**
         * @brief A file was saved.
         * @param attachmentId The file.
         * @param path Where.
         */
        void saved(const QString& attachmentId, const QString& path);

        /**
         * @brief A file could not be saved.
         * @param attachmentId The file.
         */
        void saveFailed(const QString& attachmentId);

        /**
         * @brief A file could not be saved because its hub's host is away (17g-6b): it can be saved once the host is back.
         * @param attachmentId The file.
         */
        void saveWaitsForHost(const QString& attachmentId);

    private:
        AttachmentFiles();

        /**
         * @brief Where a file is kept, whether or not it is there.
         * @param id The file.
         * @param dm Whether it is in a DM.
         * @return The path; empty for a DM while no account is known.
         */
        QString pathFor(const QString& id, bool dm) const;

        /** @brief Where an existing copy is, if any: its own place, or the other one. */
        QString existing(const QString& id, bool dm) const;

        /**
         * @brief A file as one id and one key, which is what can load, fail or be saved.
         * @param f The file.
         * @return A key for status_, failed_ and pendingSaves_.
         */
        static QString slotOf(const File& f);

        /**
         * @brief Whether a token names an id another key has already opened.
         * @param f The file, as one message names it.
         * @return true if the id is known to open with a different key.
         */
        bool foreignKey(const File& f) const;

        void onSaved(const QString& id, const QString& partPath);
        void onFailed(const QString& id, const QString& error);
        void onProgress(const QString& id, qint64 received, qint64 total);

        /** @brief Decrypts to a chosen path off the UI thread. */
        void decryptTo(const File& f, const QString& sealed, const QString& path);

        /** @brief Keeps the channel files' cache within its budget. */
        void pruneCache();

        network::AttachmentTransfer* transfer_ = nullptr;
        QString dmAccount_;
        QSet<QString> noteIds_;                    ///< See markNoteIds().
        qint64 serverMaxBytes_ = 0;                ///< See setServerMaxBytes(); 0 for none named.
        qint64 dmDiskBytes_ = -1;                  ///< The DM folder's size, as counted; -1 before it is.

        QHash<QString, QByteArray> verifiedKey_;  ///< The key each id's file opened with.
        QMultiHash<QString, File> waiting_;       ///< Descriptors waiting on a download, by id.
        QHash<QString, Status> status_;           ///< By slot, for what is loading, failed or saved.
        QHash<QString, bool> failed_;             ///< Failed slots; true when it will not come right.
        QSet<QString> hostAway_;                  ///< Failed slots whose hub's host was away (HOST_OFFLINE): they load when it is back.
        QSet<QString> dmIds_;                     ///< Ids that belong to DMs.
        QSet<QString> ephemeralIds_;              ///< DM ids never to be kept past this login.
        QHash<QString, QString> pendingSaves_;    ///< Paths to save to once a fetch lands, by slot.
        int writesSincePrune_ = 0;
    };

}
