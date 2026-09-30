/**
 * @file ComposerAttachments.h
 * @brief The images a message being written will carry.
 * @author SashexSRB
 *
 * An image starts uploading as soon as it is attached, so by the time the
 * text is written it is usually there already. Each is prepared first, off
 * the UI thread: metadata removed, compressed, then sealed under its own key
 * (see ImagePrep.h and AttachmentCrypto.h). What the message then says about
 * each is a MessageMarkup::Attachment.
 *
 * Uploads go where the composer was pointed when the image was added, a
 * channel or one DM peer, because a DM file is only ever fetchable by the
 * person it was uploaded for. Switching conversation discards them.
 */

#pragma once

#include "src/utils/MessageMarkup.h"

#include <QByteArray>
#include <QObject>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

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

        /** @brief Most images one message may carry. */
        static constexpr int kMaxPerMessage = 10;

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
         * @brief Attaches files from disk.
         * @param paths The files.
         * @param dmPeerId The DM peer they go to, empty for the current channel.
         */
        void addFiles(const QStringList& paths, const QString& dmPeerId);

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

        /** @return Whether every attached image is uploaded and can be named in a message. */
        bool allReady() const;

        /** @return Whether any attached image has failed. */
        bool anyFailed() const;

        /** @return What the message should say about each image, in order. */
        QVector<Attachment> attachments() const;

        /** @return The server's ids for the images, which a channel message lists in clear. */
        QStringList attachmentIds() const;

        /**
         * @brief The message has gone: keeps this client's copies and empties the tray.
         * @param dm Whether it went to a DM.
         * @param persist For a DM, whether the conversation is kept.
         */
        void commitSent(bool dm, bool persist);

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

        /**
         * @brief An image could not be uploaded, or not prepared.
         * @param error What to tell the user.
         */
        void uploadFailed(const QString& error);

    private:
        enum class State { Preparing, Uploading, Ready, Failed };

        struct Item {
            QString    key;          ///< Local handle, for the tray.
            QString    name;         ///< File name as it will be sent.
            QString    dmPeerId;     ///< Where the upload goes; empty for a channel.
            State      state = State::Preparing;
            QByteArray file;         ///< Prepared, before sealing.
            QByteArray blob;         ///< Sealed, as uploaded.
            Attachment attachment;   ///< Complete once uploaded.
            QString    uploadRef;
            QPixmap    thumb;
            double     progress = 0;
            QString    error;
            bool       disconnected = false; ///< Failed for want of a connection.
        };

        void add(const QByteArray& bytes, const QString& name, const QString& dmPeerId);
        void remove(const QString& key);
        void upload(Item& item);
        Item* byKey(const QString& key);
        Item* byRef(const QString& ref);
        void refreshTray();

        DynQTextEdit* editor_;
        network::AttachmentTransfer* transfer_;
        ui::IUserPrompts* prompts_;
        QVector<Item> items_;
        QString waitingText_;
        quint64 nextKey_ = 0;
    };

}
