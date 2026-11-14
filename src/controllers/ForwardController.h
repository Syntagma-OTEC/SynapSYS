/**
 * @file ForwardController.h
 * @brief Forwarding a message to up to five channels or people, and drawing where a forward came from.
 * @author SashexSRB
 *
 * A forward is a copy (model/Forward.h): its words as they were, and its
 * files and pictures sealed again under keys of their own and uploaded again
 * for each place, under the usual limits, so the copy stays whole after the
 * original goes and opens for people who cannot see where it came from. A
 * note goes as a message of its own just before it. Into a channel the
 * server checks the copy against its source before it keeps it; into a
 * direct message only the two people in it can read it, as with any other.
 */

#pragma once

#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/dialogs/ForwardDialog.h"
#include "src/utils/MessageMarkup.h"

#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <functional>

class ChatPage;
class UiMessageModel;

namespace synapsys::network { class AttachmentTransfer; class SocketManager; }
namespace synapsys::session { class ClientSession; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ChannelController;
    class DmConversationController;
    class DmMessageController;
    class ThreadController;
    class UiController;

    /**
     * @class ForwardController
     * @brief Asks where to, gathers the source's files, seals and uploads them again per place, and sends the copies.
     */
    class ForwardController : public QObject {
        Q_OBJECT

    public:
        ForwardController(ChatPage* page, UiController* uiController, ChannelController* channelController,
                          ThreadController* threadController, DmMessageController* dmMessages,
                          DmConversationController* dmConversations, network::SocketManager* socketManager,
                          network::AttachmentTransfer* transfer, session::ClientSession* session, ui::IUserPrompts* prompts,
                          QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

        /**
         * @brief Whether a conversation may take this forward (17g-3): never one the home server closed; a linked
         *        server's person only while files go to them and each file fits their cap.
         * @param check Given the person's store key and the sizes of the files the forward carries (none for words).
         */
        void setDmTargetCheck(std::function<bool(const QString& peer, const QVector<qint64>& fileSizes)> check) {
            dmTargetCheck_ = std::move(check);
        }

        /** @return Whether a message may be forwarded: a person's plain message, with words or files, out of a kept conversation. */
        bool mayForward(const QModelIndex& index) const;

        /** @brief Where a forward's box says it came from; see UiMessageDelegate::setForwardDescriber(). */
        UiMessageDelegate::ForwardSource describe(const QVariantMap& source) const;

    private:
        std::function<bool(const QString&, const QVector<qint64>&)> dmTargetCheck_;
        /** @brief The message being forwarded. */
        struct Source {
            QString content;           ///< Its text, opened, markup and all.
            bool    dm = false;        ///< From a direct message.
            QString placeId;           ///< Its channel or thread; for a DM, the other person.
            QString messageId;
            quint64 authorId = 0;
            qint64  sentMs = 0;
            QString name;              ///< Its author's name, as shown.
            QString where;             ///< Where it is, as the dialog says it.
            bool    note = false;      ///< A personal note: sent as written, with no line saying where from.
        };

        /** @brief One file or picture of a copy, sealed again for one place. */
        struct Upload {
            bool    image = false;
            QString sourceId;          ///< The source's id for it.
            QString ref;               ///< The transfer's handle while it uploads.
            QString newId;             ///< The server's id for the new upload, once in.
            QByteArray key;            ///< Its new key.
            QByteArray blob;           ///< A picture, sealed again.
            QString sealedPath;        ///< A file, sealed again.
            utils::MessageMarkup::Attachment picture;
            utils::MessageMarkup::FileAttachment file;
        };

        /** @brief The copy for one place, on its way. */
        struct Job {
            int     forward = 0;       ///< Which forward it is part of.
            ForwardDialog::Target target;
            QVector<Upload> uploads;
            int     pending = 0;       ///< Uploads not yet in.
            bool    failed = false;
        };

        /** @brief One forward to several places: what it copies, gathered once. */
        struct Forward {
            Source  source;
            QVector<ForwardDialog::Target> targets;
            QString note;
            QHash<QString, QByteArray> pictures;    ///< Each picture, opened, by its id.
            QSet<QString> waiting;                  ///< Pictures and files not here yet.
            bool    started = false;
            bool    failed = false;
        };

        void open(const QModelIndex& index);
        bool sourceOf(const QModelIndex& index, Source* out) const;
        QVector<ForwardDialog::Target> targetsFor(const Source& source) const;

        /** @brief Gathers the source's pictures and files; checks again as each arrives. */
        void gather(int forward);

        /** @brief Seals the files again for every place, and uploads them. */
        void startUploads(int forward);

        void sealFile(int job, int upload);
        void onUploaded(const QString& ref, const QString& attachmentId);
        void onUploadFailed(const QString& ref, const QString& error);

        /** @brief Sends a place its note and its copy, once every upload is in. */
        void finish(int job);

        void fail(int forward, const QString& why);
        void goToSource(const QVariantMap& source);

        /** @return Whether the channel holds back a second message for a while: slow mode, and not one who manages it. */
        bool isSlow(quint64 channelId) const;

        ChatPage*                    page_;
        UiController*                uiController_;
        ChannelController*           channelController_;
        ThreadController*            threadController_;
        DmMessageController*         dmMessages_;
        DmConversationController*    dmConversations_;
        network::SocketManager*      socketManager_;
        network::AttachmentTransfer* transfer_;
        session::ClientSession*      session_;
        ui::IUserPrompts*            prompts_;

        int nextId_ = 0;
        QHash<int, Forward> forwards_;
        QHash<int, Job> jobs_;
        QHash<QString, QPair<int, int>> uploads_;   ///< Transfer handle to job and upload.
    };

}
