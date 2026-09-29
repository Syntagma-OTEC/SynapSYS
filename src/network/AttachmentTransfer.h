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
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVector>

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
         * @param toUserId For a DM file, its recipient; empty for a channel file.
         * @return A local reference that the signals about this upload carry.
         */
        QString upload(const QByteArray& blob, const QString& toUserId = QString());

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
         * @brief Tells the server a blob is no longer needed there.
         * @param attachmentId The blob.
         */
        void release(const QString& attachmentId);

        /** @brief Fails every transfer in flight, as when the connection went. */
        void reset();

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
         * @brief A blob could not be had.
         * @param attachmentId The blob.
         * @param error "NOT_FOUND" if it is gone for good, otherwise why.
         */
        void fetchFailed(const QString& attachmentId, const QString& error);

    private:
        /** @brief An upload, queued or under way. */
        struct Upload {
            QByteArray blob;          ///< What is being sent.
            QString    toUserId;      ///< DM recipient, empty for a channel.
            QString    attachmentId;  ///< Assigned once the server takes it on.
            int        chunkSize = 0; ///< As the server set it.
            int        chunkCount = 0;
            int        nextToSend = 0;
            int        acked = 0;     ///< Chunks answered.
        };

        /** @brief A download under way. */
        struct Fetch {
            QVector<QByteArray> chunks;   ///< By index; empty until arrived.
            int chunkCount = -1;          ///< Unknown until the first answer.
            int nextToAsk = 0;
            int received = 0;
            qint64 size = 0;
        };

        void startUploads();
        void pumpUpload(const QString& ref);
        void startFetches();
        void pumpFetch(const QString& id);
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
        QHash<QString, Upload> uploads_;      ///< By ref, queued and active.
        QVector<QString> uploadQueue_;        ///< Refs not yet begun, oldest first.
        QHash<QString, QString> refById_;     ///< Active upload ref by attachment id.
        QHash<QString, Fetch> fetches_;       ///< Active downloads by id.
        QVector<QString> fetchQueue_;         ///< Waiting downloads, newest last.
        int beginsInFlight_ = 0;
        quint64 nextRef_ = 0;
    };

}
