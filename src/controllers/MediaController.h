/**
 * @file MediaController.h
 * @brief Media channels: their gallery, an item open in the viewer, and adding pictures, videos and links.
 * @author SashexSRB
 *
 * An item is a message of kind "media" (model/Media.h): its title and what
 * it shows are sealed under the channel's key like any message's words, and
 * opened here. The gallery comes from the server a page at a time, of one
 * kind of item or all of them; new, changed and deleted items come as any
 * message does. Uploading goes one file at a time, each prepared, sealed and
 * sent as composer attachments are; a link's preview is fetched here, by
 * the account adding it, never by those who see it.
 */

#pragma once

#include "src/model/Message.h"
#include "src/ui/components/elements/Media/MediaView.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class ChatPage;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; class LinkPreviewFetcher; }
namespace synapsys::ui { class IUserPrompts; }
namespace synapsys::model { struct Thread; }

namespace synapsys::controller {

    class ComposerAttachments;
    class MessageController;
    class ReactionController;
    class ThreadController;
    class UiController;

    /**
     * @class MediaController
     * @brief Drives a media channel's gallery and viewer, and adding to it.
     */
    class MediaController : public QObject {
        Q_OBJECT
    public:
        MediaController(ChatPage* page, UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, session::ClientSession* session,
                        network::AttachmentTransfer* transfer, ThreadController* threadController,
                        ReactionController* reactions, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /** @brief How large a file the server takes, as it said at login. */
        void setMaxFileBytes(qint64 bytes);

    private:
        /** @brief One file waiting to go up, and what it will be called. */
        struct Upload {
            QString channelId;
            QString path;
            QString title;
        };

        /** @return Whether a media channel is what is open. */
        bool mediaOpen() const;

        /** @brief What is open changed: the gallery, its bar's buttons, or neither. */
        void placeChanged();

        /** @brief Asks for the gallery's first page, or the next. */
        void requestPage(bool more);

        /** @brief A page of the gallery, as the server sent it. */
        void handleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief An item from its message, opened. */
        MediaView::Item itemFrom(const model::Message& sealed) const;

        /** @brief Keeps an item as it stands now, and tells the view. @p front for a new one, at the top. */
        void keep(const model::Message& sealed, bool front);

        /** @brief Shows the items known, in order. */
        void refreshView();

        /** @brief Asks for the comment counts of items whose threads are not known yet. */
        void askThreads();

        /** @brief A thread as it stands: the comments of an item, perhaps. */
        void noteThread(const model::Thread& thread);

        /** @brief Opens the item's menu: its title changed, or it deleted. */
        void showMenu(const QString& itemId, const QPoint& at);

        /** @brief Pictures and videos picked from disk, titled, and queued to go up. */
        void pickFiles();

        /** @brief Starts the next file waiting, if nothing is going up. */
        void nextUpload();

        /** @brief The file going up has: it goes as an item, or is refused. */
        void finishUpload();

        /** @brief A link asked for, its preview fetched, then added. */
        void addLink();

        /** @brief Adds the pending link with nothing the site said: by its host, named as it was asked to be. */
        void sendPlainLink();

        /** @brief Sends an item: its words sealed, what it is in clear, and the files it names. */
        void sendItem(const QString& channelId, const QString& kind, const QString& title, const QString& markup,
                      const QStringList& attachmentIds);

        /** @brief Says how the uploads are going, beside the filters. */
        void refreshStatus();

        QString seal(const QString& channelId, const QString& plain) const;
        void send(quint32 magic, const QJsonObject& request);

        QPointer<ChatPage>           page_;
        UiController*                uiController_;
        MessageController*           messageController_;
        network::SocketManager*      socketManager_;
        session::ClientSession*      session_;
        network::AttachmentTransfer* transfer_;
        ThreadController*            threadController_;
        ReactionController*          reactions_;
        ui::IUserPrompts*            prompts_;

        /** @brief The gallery shown: its channel, its filter, its items in order, and how far it goes. */
        QString channel_;
        int filter_ = 0;
        QVector<QString> order_;
        QHash<QString, model::Message> sealed_;
        QHash<QString, int> comments_;
        QSet<QString> threadsAsked_;
        bool more_ = false;
        bool loading_ = false;
        QString asked_;   ///< The page asked for: its channel, filter and cursor, so a late answer is let go.

        /** @brief The filter each gallery was left on. */
        QHash<QString, int> filters_;

        /** @brief Uploads: those waiting, the one going up, and how many there were. */
        QVector<Upload> uploads_;
        Upload current_;
        ComposerAttachments* files_ = nullptr;
        bool uploading_ = false;
        int uploadsDone_ = 0;
        int uploadsTotal_ = 0;
        qint64 maxFileBytes_ = 0;

        /** @brief A link being added: its preview fetched, then its picture uploaded. */
        network::LinkPreviewFetcher* fetcher_ = nullptr;
        ComposerAttachments* linkPicture_ = nullptr;
        struct PendingLink {
            QString channelId;
            QString link;
            QString title;
            utils::MessageMarkup::LinkPreview preview;
        };
        std::optional<PendingLink> link_;
    };

}
