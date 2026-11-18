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

#include "src/controllers/sources/ChannelSources.h"
#include "src/model/Post.h"

#include <QDateTime>
#include <QJsonArray>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <optional>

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
                               network::SocketManager* socketManager, session::ClientSession* session, const ChannelSources* sources,
                               ChannelController* channelController, ThreadController* threadController,
                               ComposerController* composer, network::AttachmentTransfer* transfer,
                               ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /** @brief Asks for a post, then posts it in the open channel. */
        void newPost();

        /** @brief Asks for the changes to a post of this account's, then saves them. */
        void editPost(const QModelIndex& index);

    signals:
        /** @brief A post this account has not pressed Got it on, and its author reminded them: its channel, title and author. */
        void postReminded(const QString& channelId, const QString& title, const QString& author);

    private:
        /** @brief What is open changed: "New post" and the panel come or go. */
        void placeChanged();

        /** @brief Asks the server which months the open channel's posts were in. */
        void requestArchive();

        /** @brief Says who may post, how new posts are told of, and the months they were in. */
        void fillPanel(const QJsonArray& months, const QJsonArray& posters);

        /** @brief One frame about posts waiting to go out. */
        void handleScheduleFrame(quint32 magic, const QJsonObject& obj);

        /** @brief Asks for the posts waiting in the open channel, for those who may post or manage posts there. */
        void requestScheduled();

        /** @brief The next channel's copy of the post going out: its cover uploaded first, then sealed and sent or kept. */
        void sendNext();

        /** @brief Seals the copy for @p channelId, its cover the one just uploaded if any; sends it, or keeps it to schedule. */
        void buildCopy(const QString& channelId);

        /** @brief Asks for a waiting post's every copy, then for the changes, then saves them. */
        void editScheduled(const QString& groupId);

        /** @brief The changes to a waiting post, once its copies are here. */
        void showScheduledEdit(const QJsonObject& answer);

        /** @brief Asks how many got the posts that ask among rows @p first to @p last of the open channel, each once. */
        void askAcksIn(int first, int last);

        /** @brief Who has not pressed Got it on a post, with a way to remind them. */
        void showMissing(const QModelIndex& index);

        /** @brief Reminds those who have not, after asking. */
        void remind(const QString& messageId, const QString& title);

        /** @return The other announcement channels this account may post in, named, the open one left out. */
        QVector<QPair<QString, quint64>> otherPostChannels() const;

        /** @return Whether an announcements channel is what is open. */
        bool announcementsOpen() const;

        ChatPage*               page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        const ChannelSources*   sources_;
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

        /** @brief The cover being uploaded for the copy waiting for it. */
        ComposerAttachments* cover_ = nullptr;
        bool    pending_ = false;

        /** @brief A post going out: its words, its cover, the channels it goes to in order, and when; its copies so far. */
        struct Outgoing {
            QString title;
            QString body;
            synapsys::model::posts::Layout layout = synapsys::model::posts::Layout::Banner;
            QString coverPath;
            QStringList channels;
            QDateTime at;            ///< Invalid for now.
            int next = 0;
            QJsonArray copies;       ///< For later: each copy as the server keeps it.
            bool confirm = false;    ///< It asks its readers to press Got it.
        };
        std::optional<Outgoing> out_;

        /** @brief The posts waiting in the open channel, as the server sent them, and the archive last shown with them. */
        QJsonArray scheduled_;
        QJsonArray months_;
        QJsonArray posters_;
        QString editAsked_;

        /** @brief Posts of the open channel whose counts were asked for, and those to ask again in a moment. */
        QSet<QString> acksAsked_;
        QSet<QString> acksAgain_;
        QTimer* acksRefresh_ = nullptr;
    };

}
