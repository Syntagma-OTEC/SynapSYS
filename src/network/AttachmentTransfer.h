/**
 * @file AttachmentTransfer.h
 * @brief Moves encrypted attachment blobs to and from the server, in chunks.
 * @author SashexSRB
 *
 * Only ever handles blobs that are already sealed (see AttachmentCrypto.h),
 * so nothing here knows or cares what they hold.
 *
 * Every chunk is answered, and only a few are in flight at once: enough to
 * keep the line busy, few enough that each one fits in the socket's buffer,
 * because writes happen on the UI thread and a write that had to wait for the
 * network would freeze the window. Downloads are served newest request first,
 * since the image asked for last is the one most likely on screen.
 *
 * Images travel through memory. Files and videos, which may be as large as
 * the server allows, go from disk and to disk a chunk at a time instead.
 *
 * A Plexus Hub's files (protocol 66) go to the home server with scope "hub"
 * and their blob's hash is taken as the chunks go; they are fetched from the
 * hub's host by the id it keeps them under, and a blob whose hash is not the
 * one its post signed is never handed on, so it is never decrypted.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

#include <sodium.h>

class QFile;

namespace synapsys::network {

    class SocketManager;

    /**
     * @class AttachmentTransfer
     * @brief Chunked uploads and downloads over the session.
     */
    class AttachmentTransfer : public QObject {
        Q_OBJECT

    public:
        /**
         * @brief Constructs the transfer.
         * @param socket The session to send on.
         * @param parent Owner.
         */
        explicit AttachmentTransfer(SocketManager* socket, QObject* parent = nullptr);

        /**
         * @brief Queues an upload.
         * @param blob The sealed file.
         * @param toUserId For a DM file, its recipient's store key (a linked server's person goes with toServer, 17g-3); empty for a channel file.
         * @return A local reference that the signals about this upload carry.
         */
        QString upload(const QByteArray& blob, const QString& toUserId = QString());

        /**
         * @brief Queues an upload of a sealed file on disk, read a chunk at a time.
         * @param path The sealed file; it must stay where it is until the upload ends.
         * @param toUserId For a DM file, its recipient's store key (a linked server's person goes with toServer, 17g-3); empty for a channel file.
         * @return A local reference that the signals about this upload carry,
         *         empty if the file cannot be read.
         */
        QString uploadFile(const QString& path, const QString& toUserId = QString());

        /**
         * @brief Stops an upload, and has the server drop what it holds of it.
         * @param ref The upload.
         */
        void cancelUpload(const QString& ref);

        /**
         * @brief Asks for a blob. Asking again while it is on its way does nothing.
         * @param attachmentId The server's id for it.
         */
        void fetch(const QString& attachmentId);

        /**
         * @brief Asks for a blob to be written to a file as it arrives, instead of held in memory.
         *
         * Asking again while it is on its way does nothing. The file is
         * deleted again if the download fails.
         *
         * @param attachmentId The server's id for it.
         * @param path Where to write it; replaced if it exists.
         * @param maxBytes The most the blob may be, from what its message says: the
         *        server's claims about its size are held to it.
         */
        void fetchToFile(const QString& attachmentId, const QString& path, qint64 maxBytes);

        /**
         * @brief Whether a blob is being fetched or waiting to be.
         * @param attachmentId The blob.
         * @return true if so.
         */
        bool isFetching(const QString& attachmentId) const;

        /**
         * @brief Tells the server a blob is no longer needed there.
         * @param attachmentId The blob.
         */
        void release(const QString& attachmentId);

        /** @brief Fails every transfer in flight, as when the connection went. */
        void reset();

        // --- Plexus Hub files (protocol 66) ---

        /** @return The upload target for a hub's file (the toUserId upload() takes): its host and the hub. */
        static QString hubTarget(const QString& hostFp, const QString& hub);

        /** @return Whether an upload target names a hub (hubTarget()). */
        static bool isHubTarget(const QString& target);

        /** @brief Where a hub's file is fetched from, and what it must be. */
        struct HubFile {
            QString hostFp;          ///< The hub's host; empty for this server.
            QString hub;
            QString wireId;          ///< The id the host keeps it under.
            QByteArray hash;         ///< BLAKE2b-256 of the sealed blob, 32 bytes: the one its post signed.
            qint64 size = 0;         ///< The blob's size as the host said it; 0 when not said.
        };

        /**
         * @brief Names a hub's file by the id this client keeps it under (hubwire::localFileId()): a fetch of that id goes
         *        to the hub with the host's id, and what comes is checked against the hash before anyone sees it.
         */
        void setHubFile(const QString& localId, const HubFile& file);

        /** @brief Forgets the hub files named, as at logout. */
        void clearHubFiles();

        /** @return Whether @p localId names a hub's file (setHubFile()). */
        bool isHubFile(const QString& localId) const { return hubFiles_.contains(localId); }

        /**
         * @brief Where a linked server's person's server fingerprint comes from, for an upload to them (17g-3,
         *        SocketManager::fingerprintOfPeer()); without it such an upload fails.
         */
        void setFingerprintOf(std::function<QString(const QString& peerKey)> fingerprintOf) { fingerprintOf_ = std::move(fingerprintOf); }

    public slots:
        /**
         * @brief Takes an answer from the server.
         * @param magic Which answer.
         * @param obj Its body.
         */
        void handleFrame(quint32 magic, const QJsonObject& obj);

    signals:
        /**
         * @brief More of an upload has been taken by the server.
         * @param ref The upload.
         * @param sent Bytes acknowledged so far.
         * @param total Bytes in all.
         */
        void uploadProgress(const QString& ref, qint64 sent, qint64 total);

        /**
         * @brief An upload is stored.
         * @param ref The upload.
         * @param attachmentId The server's id for it, which the message will name.
         */
        void uploadFinished(const QString& ref, const QString& attachmentId);

        /**
         * @brief A hub file's upload is stored: the hash of the blob as sent, which its post names (right before
         *        uploadFinished()).
         * @param ref The upload.
         * @param hash BLAKE2b-256 of the blob, 64 lower-case hex digits.
         */
        void uploadHashed(const QString& ref, const QString& hash);

        /**
         * @brief An upload was refused or lost.
         * @param ref The upload.
         * @param error The server's code, or "DISCONNECTED".
         */
        void uploadFailed(const QString& ref, const QString& error);

        /**
         * @brief A blob has arrived whole.
         * @param attachmentId The blob.
         * @param blob Its bytes, still sealed.
         */
        void fetchFinished(const QString& attachmentId, const QByteArray& blob);

        /**
         * @brief A blob asked for with fetchToFile() is on disk, whole.
         * @param attachmentId The blob.
         * @param path Where it is, still sealed.
         */
        void fetchSaved(const QString& attachmentId, const QString& path);

        /**
         * @brief More of a blob has arrived.
         * @param attachmentId The blob.
         * @param received Bytes so far.
         * @param total Bytes in all.
         */
        void fetchProgress(const QString& attachmentId, qint64 received, qint64 total);

        /**
         * @brief A blob could not be had.
         * @param attachmentId The blob.
         * @param error "NOT_FOUND" if it is gone for good, otherwise why.
         */
        void fetchFailed(const QString& attachmentId, const QString& error);

    private:
        /** @brief An upload, queued or under way. */
        struct Upload {
            QByteArray blob;          ///< What is being sent, when it is in memory.
            std::shared_ptr<QFile> file; ///< Where it is read from, when it is on disk.
            qint64     size = 0;      ///< Its size, either way.
            QString    toUserId;      ///< DM recipient, empty for a channel.
            QString    attachmentId;  ///< Assigned once the server takes it on.
            int        chunkSize = 0; ///< As the server set it.
            int        chunkCount = 0;
            int        nextToSend = 0;
            int        acked = 0;     ///< Chunks answered.
            std::shared_ptr<crypto_generichash_state> hash; ///< A hub file's: the chunks sent so far, in order.
        };

        /** @brief A download under way. */
        struct Fetch {
            QVector<QByteArray> chunks;   ///< By index; empty until arrived.
            QVector<bool> have;           ///< By index, whether that chunk has arrived; a second answer counts for nothing.
            int chunkCount = -1;          ///< Unknown until the first answer.
            int nextToAsk = 0;
            int received = 0;
            qint64 size = 0;
            qint64 bytes = 0;             ///< Received so far.
            QString path;                 ///< For a download to disk, where; empty for one to memory.
            qint64 maxBytes = 0;          ///< For a download to disk, the most it may be.
            std::shared_ptr<QFile> out;   ///< For a download to disk, open once its size is known.
            QString wireId;               ///< A hub file's: the id asked of the server; empty for any other.
            QString hostFp;               ///< A hub file's: its hub's host (empty for this server).
            QString hub;                  ///< A hub file's: its hub.
            std::shared_ptr<crypto_generichash_state> hash; ///< A hub file's: the chunks hashed so far, in order.
            int hashed = 0;               ///< Chunks in the hash.
            int refusals = 0;             ///< A hub file's RATE_LIMITED answers since the last chunk that landed.
            QHash<int, QByteArray> early; ///< A hub file's chunks that came before the ones ahead of them in the hash.
        };

        /** @brief Where a download to disk waiting its turn will go. */
        struct Target {
            QString path;
            qint64 maxBytes = 0;
        };

        /**
         * @brief Ends a download that went wrong, deleting what it wrote.
         * @param id The blob.
         * @param error Why.
         */
        void failFetch(const QString& id, const QString& error);

        /**
         * @brief Takes one chunk of a download.
         *
         * A chunk is counted once, whatever number of times it is answered, so
         * a download is complete only when every one of its chunks is in.
         *
         * @return false if the answer is not one it could have been.
         */
        bool takeChunk(Fetch& f, int index, const QByteArray& data);

        /** @brief Starts what is queued on the next pass of the event loop. */
        void startSoon();

        void startUploads();
        void pumpUpload(const QString& ref);
        void startFetches();
        void pumpFetch(const QString& id);

        /** @return ATTACH_FETCH's body for chunk @p index of @p id: a hub file's with its host's id, hub and host. */
        QJsonObject fetchBody(const QString& id, const Fetch& f, int index) const;

        /** @brief Takes a hub file's chunk into its hash, in order. */
        static void hashChunk(Fetch& f, int index, const QByteArray& data);

        /** @return Whether a finished hub file's hash is the one its post signed (true for any other file). */
        bool hashOk(const QString& id, Fetch& f) const;
        void failUpload(const QString& ref, const QString& error);

        /** @brief Chunks one upload may have unanswered. */
        static constexpr int kUploadWindow = 2;

        /** @brief Chunks one download may have unanswered. */
        static constexpr int kFetchWindow = 3;

        /** @brief Uploads under way at once; the server allows four per connection. */
        static constexpr int kActiveUploads = 2;

        /** @brief Downloads under way at once. */
        static constexpr int kActiveFetches = 3;

        SocketManager* socket_;
        std::function<QString(const QString&)> fingerprintOf_;
        QHash<QString, Upload> uploads_;      ///< By ref, queued and active.
        QVector<QString> uploadQueue_;        ///< Refs not yet begun, oldest first.
        QHash<QString, QString> refById_;     ///< Active upload ref by attachment id.
        QHash<QString, Fetch> fetches_;       ///< Active downloads by id.
        QVector<QString> fetchQueue_;         ///< Waiting downloads, newest last.
        QHash<QString, Target> targets_;      ///< Where waiting downloads to disk go, by id.
        QHash<QString, HubFile> hubFiles_;    ///< Hub files by the id this client keeps them under.
        QHash<QString, QString> localByWire_; ///< A hub file fetch under way: the host's id -> the local id.
        QHash<QString, quint64> hubStamp_;    ///< hubFiles_' last use, for dropping the longest unused.
        QHash<QString, quint64> hubKnown_;    ///< Local ids ever named as hub files (bounded): never fetched plain.
        quint64 hubClock_ = 0;
        quint64 generation_ = 0;              ///< Moves on at reset() and clearHubFiles(): timers of before do nothing.

        /** @brief RATE_LIMITED refusals in a row, with no chunk landing between them, before a hub file fails. */
        static constexpr int kMaxRateRetries = 10;
        int beginsInFlight_ = 0;
        quint64 nextRef_ = 0;
    };

}
