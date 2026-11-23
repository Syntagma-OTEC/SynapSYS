/**
 * @file ComposerAttachments.h
 * @brief The images, files and videos a message being written will carry.
 * @author SashexSRB
 *
 * Anything attached starts uploading as soon as it is attached, so by the
 * time the text is written it is usually there already. Each is prepared
 * first, off the UI thread. An image has its metadata removed, is compressed,
 * then sealed under its own key (see ImagePrep.h and AttachmentCrypto.h),
 * and the message names it with a MessageMarkup::Attachment. A file is
 * sealed as it is, in segments, to a file of its own, and uploaded from
 * there (see FileCrypto.h); the message names it with a
 * MessageMarkup::FileAttachment. A video is a file with a poster: a frame
 * from its start, found by VideoProbe, which goes as an image of its own.
 *
 * An image too large to send as one goes as a file instead; a file larger
 * than the server takes is refused before anything is uploaded.
 *
 * Uploads go where the composer was pointed when the image was added, a
 * channel or one DM peer, because a DM file is only ever fetchable by the
 * person it was uploaded for. Switching conversation discards them.
 */

#pragma once

#include "src/ui/components/elements/DynQTextEdit/AttachmentTray.h"
#include "src/content/MessageMarkup.h"

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <optional>

class DynQTextEdit;

namespace synapsys::network { class AttachmentTransfer; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    /**
     * @class ComposerAttachments
     * @brief Prepares, uploads and lists the images attached in the composer.
     */
    class ComposerAttachments : public QObject {
        Q_OBJECT

    public:
        using Attachment = utils::MessageMarkup::Attachment;
        using FileAttachment = utils::MessageMarkup::FileAttachment;

        /** @brief Most uploads one message may carry; a video counts twice, for its poster. */
        static constexpr int kMaxPerMessage = utils::MessageMarkup::kMaxPerMessage;

        /** @brief The largest file the server takes until it has said, as it does at login. */
        static constexpr qint64 kDefaultMaxFileBytes = 25ll * 1024 * 1024;

        /**
         * @struct Ready
         * @brief One picture or video that is uploaded, as a message names it.
         */
        struct Ready {
            bool video = false;
            Attachment image;                   ///< A picture.
            FileAttachment file;                ///< A video.
            std::optional<Attachment> poster;   ///< A video's poster, once it is uploaded too.
        };

        /**
         * @brief Constructs it.
         * @param editor The composer, whose tray shows the images; null for images
         *        sent on their own at once, such as a picked GIF, with no tray.
         * @param transfer Uploads go through this.
         * @param prompts Tells the user when an image cannot be taken; null to say nothing,
         *        as for a link preview's picture, which is simply left out.
         * @param parent Owner.
         */
        ComposerAttachments(DynQTextEdit* editor, network::AttachmentTransfer* transfer,
                            ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /**
         * @brief Attaches files from disk: images as images, videos as videos, sounds as sounds, anything else as a file.
         * @param paths The files.
         * @param dmPeerId The DM peer they go to, empty for the current channel.
         */
        void addFiles(const QStringList& paths, const QString& dmPeerId);

        /**
         * @brief Takes pictures and videos only, for a reflex's post: anything else, or a picture too large to be
         *        shown as one, is refused rather than sent as a file.
         * @param only true for pictures and videos only.
         */
        void setPicturesAndVideosOnly(bool only) { picturesAndVideosOnly_ = only; }

        /**
         * @brief Attaches a sound, for a media channel: checked as receivers will check it, and its length found.
         * @param path The sound.
         * @param coverPath A picture to show for it; empty for none.
         * @param dmPeerId The DM peer it goes to, empty for the current channel.
         */
        void addSound(const QString& path, const QString& coverPath, const QString& dmPeerId);

        /**
         * @brief How large a file the server takes, as it said at login.
         * @param bytes The limit.
         */
        void setMaxFileBytes(qint64 bytes) { maxFileBytes_ = bytes > 0 ? bytes : kDefaultMaxFileBytes; }

        /** @brief Most the pictures and files of personal notes take on the device, all together. */
        static constexpr qint64 kMaxLocalBytes = 1024LL * 1024 * 1024;

        /**
         * @brief Keeps what is added here instead of uploading it: for a personal notebook.
         *
         * Each gets an id of its own, marked as a note's, and is written to
         * noteFilesDir() by commitSent(). Change it only while the tray is empty.
         */
        void setLocal(bool local) { local_ = local; }
        bool isLocal() const { return local_; }

        /** @return What the notes' pictures and files take on disk now. */
        static qint64 localBytes();

        /**
         * @brief Attaches an image that is not a file, such as a pasted one.
         * @param bytes The image.
         * @param name A name for it.
         * @param dmPeerId The DM peer it goes to, empty for the current channel.
         */
        void addData(const QByteArray& bytes, const QString& name, const QString& dmPeerId);

        /** @return The first image's thumbnail, once it is prepared; null before. */
        QPixmap firstThumb() const { return items_.isEmpty() ? QPixmap() : items_.first().thumb; }

        /** @return Whether nothing is attached. */
        bool isEmpty() const { return items_.isEmpty(); }

        /** @return Whether everything attached is uploaded and can be named in a message. */
        bool allReady() const;

        /** @return Whether anything attached has failed. */
        bool anyFailed() const;

        /** @return What the message should say about each image, posters included, in order. */
        QVector<Attachment> attachments() const;

        /** @return What the message should say about each file and video, in order. */
        QVector<FileAttachment> files() const;

        /** @return The server's ids for everything uploaded, which a channel message lists in clear. */
        QStringList attachmentIds() const;

        /**
         * @return For a hub's uploads (AttachmentTransfer::hubTarget()), the hash of each blob as sent by the server's id
         *         for it, which the post signs (protocol 66); empty for anything else.
         */
        QHash<QString, QString> blobHashes() const;

        /** @return The pictures and videos that are uploaded, in the order they were added; a video with its poster. */
        QVector<Ready> readyInOrder() const;

        /** @return What a tray shows of them: one tile each, a video's poster on its own tile. */
        QVector<AttachmentTray::Item> trayItems() const;

        /** @return How many there are, a video and its poster as one. */
        int shownCount() const;

        /**
         * @brief Takes one off, a video with its poster, and has the server drop what it holds of it.
         * @param key Its tray key.
         */
        void remove(const QString& key);

        /**
         * @brief A video's tile: its poster with a play mark on it.
         * @param poster The poster.
         * @return It, marked.
         */
        static QPixmap withPlayMark(const QPixmap& poster);

        /**
         * @brief The message has gone: keeps this client's copies and empties the tray.
         * @param dm Whether it went to a DM.
         * @param persist For a DM, whether the conversation is kept.
         * @param keepAs The id each copy is kept under, from the server's (a hub's post names its own); none keeps the server's.
         */
        void commitSent(bool dm, bool persist, const std::function<QString(const QString&)>& keepAs = {});

        /** @brief Discards everything attached, and what the server holds of it. */
        void clear();

        /** @brief Uploads again whatever failed only because the connection went. */
        void retryDisconnected();

        /**
         * @brief A line for the tray while the message waits for its images.
         * @param text The line; empty for none.
         */
        void setWaitingText(const QString& text);

    signals:
        /** @brief The last attached image has finished uploading. */
        void allUploaded();

        /** @brief An image was prepared, so its thumbnail can be shown. */
        void imagePrepared();

        /** @brief Something attached changed: added, prepared, further along, done, failed or taken off. */
        void trayChanged();

        /**
         * @brief An image could not be uploaded, or not prepared.
         * @param error What to tell the user.
         */
        void uploadFailed(const QString& error);

        /**
         * @brief The last image waiting to be prepared was refused: nothing is left to upload.
         *
         * The refusal was told to the user already. For the one that waits on this tray to go on without it.
         */
        void lastRefused();

    private:
        enum class State { Preparing, Uploading, Ready, Failed };

        /** @brief What an item is sent as. */
        enum class Kind {
            Image,  ///< Prepared and sealed in memory, shown in the message.
            File,   ///< Sealed to disk and uploaded from there, shown as a card.
            Video,  ///< A file with a poster.
            Sound,  ///< A file with a cover, for a media channel.
            Poster  ///< A video's poster or a sound's cover: an image, not in the tray, going with it.
        };

        /** @return Whether an item of @p kind is sealed to disk and sent as a file. */
        static bool onDisk(Kind kind) { return kind == Kind::File || kind == Kind::Video || kind == Kind::Sound; }

        struct Item {
            QString    key;          ///< Local handle, for the tray.
            Kind       kind = Kind::Image;
            QString    name;         ///< File name as it will be sent.
            QString    dmPeerId;     ///< Where the upload goes; empty for a channel.
            State      state = State::Preparing;
            QByteArray file;         ///< An image, prepared, before sealing.
            QByteArray blob;         ///< An image, sealed, as uploaded.
            Attachment attachment;   ///< An image, complete once uploaded.
            QString    sourcePath;   ///< Where a file came from on disk, if it did.
            QString    sealedPath;   ///< A file, sealed, as uploaded.
            FileAttachment fileInfo; ///< A file, video or sound, complete once uploaded.
            QString    posterKey;    ///< A video's poster item, or a sound's cover; empty for none.
            QString    videoKey;     ///< A poster's video or sound item.
            QString    uploadRef;
            QString    blobHash;     ///< A hub's upload: the blob's hash as sent (protocol 66).
            QPixmap    thumb;
            double     progress = 0;
            QString    error;
            bool       disconnected = false; ///< Failed for want of a connection.
            bool       probed = true;        ///< A sound: whether it is known to play, as it must be before it is sent.
            bool       mustPlay = false;     ///< A sound for a media channel: refused if it does not play, not sent as a file.
        };

        void add(const QByteArray& bytes, const QString& name, const QString& dmPeerId,
                 const QString& sourcePath = QString(), Kind kind = Kind::Image, const QString& videoKey = QString());
        /** @return The new item's key, or empty if it was refused. */
        QString addFile(const QString& path, const QString& dmPeerId, Kind kind = Kind::File);
        void probeVideo(const QString& key, const QString& path);
        void probeSound(const QString& key, const QString& path);

        /** @return The places taken of kMaxPerMessage: a video or a sound two, for its picture, made or still to come. */
        int slotsUsed() const;
        void upload(Item& item);
        void discardItem(const Item& item);
        Item* byKey(const QString& key);
        Item* byRef(const QString& ref);
        void refreshTray();

        DynQTextEdit* editor_;
        network::AttachmentTransfer* transfer_;
        ui::IUserPrompts* prompts_;
        QVector<Item> items_;
        QString waitingText_;
        quint64 nextKey_ = 0;
        qint64 maxFileBytes_ = kDefaultMaxFileBytes;
        bool picturesAndVideosOnly_ = false;
        bool local_ = false;   ///< See setLocal().
    };

}
