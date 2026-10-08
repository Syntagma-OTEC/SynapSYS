/**
 * @file AnnouncementController.h
 * @brief Announcements channels: writing and changing posts, their comments, and the panel beside them.
 * @author SashexSRB
 *
 * A post is a message of kind "post" (model/Post.h): its title and body
 * sealed under the channel's key, its cover an uploaded picture named in the
 * body. Whoever may create posts in the channel gets "New post"; everyone
 * reads, reacts and comments, in the thread each post starts. The panel says
 * who may post, how this device tells of new posts, and which months they
 * were in.
 */

#pragma once

#include "src/model/Post.h"

#include <QJsonArray>
#include <QModelIndex>
#include <QObject>
#include <QString>

class ChatPage;
class QTimer;
class SidePanel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ChannelController;
    class ComposerAttachments;
    class ComposerController;
    class MessageController;
    class ThreadController;
    class UiController;

    /**
     * @class AnnouncementController
     * @brief Drives "New post", post edits, comments and the announcements panel.
     */
    class AnnouncementController : public QObject {
        Q_OBJECT
    public:
        AnnouncementController(ChatPage* page, UiController* uiController, MessageController* messageController,
                               network::SocketManager* socketManager, session::ClientSession* session,
                               ChannelController* channelController, ThreadController* threadController,
                               ComposerController* composer, network::AttachmentTransfer* transfer,
                               ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

        /** @brief How this device tells of a channel's new posts. */
        enum class Notify { All, Mentions, Off };

        /** @return How this device tells of @p channelId's new posts; all of them unless said otherwise. */
        static Notify notifyFor(const QString& channelId);

    public slots:
        /** @brief Asks for a post, then posts it in the open channel. */
        void newPost();

        /** @brief Asks for the changes to a post of this account's, then saves them. */
        void editPost(const QModelIndex& index);

    private:
        /** @brief What is open changed: "New post" and the panel come or go. */
        void placeChanged();

        /** @brief Asks the server which months the open channel's posts were in. */
        void requestArchive();

        /** @brief Says who may post, how new posts are told of, and the months they were in. */
        void fillPanel(const QJsonArray& months, const QJsonArray& posters);

        /** @brief Seals a post and sends it, its cover named in it once uploaded. */
        void send(const QString& channelId, const QString& title, const QString& body,
                  synapsys::model::posts::Layout layout);

        /** @return Whether an announcements channel is what is open. */
        bool announcementsOpen() const;

        ChatPage*               page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ChannelController*      channelController_;
        ThreadController*       threadController_;
        ComposerController*     composer_;
        ui::IUserPrompts*       prompts_;

        SidePanel* panel_ = nullptr;
        QTimer*    archiveRefresh_ = nullptr;

        /**
         * @brief The channel whose archive was last asked for while it stays open, or 0.
         *
         * placeChanged() comes for every change of permissions as well as of
         * channel, several at login: the archive is asked for once per opening,
         * and again only as posts come.
         */
        quint64 archiveFor_ = 0;

        /** @brief The cover being uploaded, and the post waiting for it. */
        ComposerAttachments* cover_ = nullptr;
        QString pendingChannel_, pendingTitle_, pendingBody_;
        synapsys::model::posts::Layout pendingLayout_ = synapsys::model::posts::Layout::Banner;
        bool    pending_ = false;
    };

}
