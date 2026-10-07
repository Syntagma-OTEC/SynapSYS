/**
 * @file ForumController.h
 * @brief Forum channels: their list of posts, a post's replies, its solution, tags and guidelines.
 * @author SashexSRB
 *
 * A forum's middle lists its posts, searched, filtered by tag and ordered as
 * asked; the server keeps what the list needs (model/Forum.h). A post opened
 * shows its replies where the list was, through ThreadController: its thread
 * is a thread like any other, its post on top. The panel beside says the
 * forum's guidelines, tags and counts; or, with a post open, whether it is
 * solved, who follows it and who wrote in it.
 */

#pragma once

#include "src/model/Forum.h"
#include "src/model/Message.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QModelIndex>
#include <QObject>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>

class ChatPage;
class QMenu;
class QTimer;
class SidePanel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class AttachmentTransfer; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ComposerAttachments;
    class ComposerController;
    class MessageController;
    class ThreadController;
    class UiController;

    /**
     * @class ForumController
     * @brief Drives a forum's list, its posts, their panel, and writing and changing them.
     */
    class ForumController : public QObject {
        Q_OBJECT
    public:
        ForumController(ChatPage* page, UiController* uiController, MessageController* messageController,
                        network::SocketManager* socketManager, session::ClientSession* session,
                        ThreadController* threadController, ComposerController* composer,
                        network::AttachmentTransfer* transfer, ui::IUserPrompts* prompts, QObject* parent = nullptr);

        /** @brief Connects everything. Call once. */
        void connectSignals();

    public slots:
        /** @brief Asks for a post, then posts it in the open forum. */
        void newPost();

        /** @brief Asks for the changes to a post of this account's, then saves them. */
        void editPost(const QModelIndex& index);

        /** @brief Opens a post of the open forum, by its message's id. */
        void openPost(const QString& postId);

    private:
        /** @return Whether a forum is what is open. */
        bool forumOpen() const;

        /** @brief What is open changed: the list, its panel and "New post" come or go. */
        void placeChanged();

        /** @brief Asks for the first page of the list, as filtered now. */
        void requestList(int offset = 0);

        /** @brief The forum's guidelines and tags, asked for again. */
        void requestSettings();

        /** @brief A page of the list, as the server sent it. */
        void showList(const QJsonObject& page);

        /** @brief The forum's guidelines and tags, as the server sent them. */
        void showSettings(const QJsonObject& settings);

        /** @brief The panel beside: about the forum, or about the post open. */
        void fillPanel();

        /** @brief The post open, as the server sent it: opened, or brought up to date. */
        void showPost(const QJsonObject& answer);

        /** @brief Seals a post and sends it, its files named in it once uploaded. */
        void send(const QString& channelId, const QString& title, const QString& body, const QStringList& tags);

        /** @brief A post's menu in the list: open it, pin it, delete it. */
        void showPostMenu(const QString& postId, const QPoint& globalPos);

        /** @brief What a reply's menu adds, in a post's replies: marking it as the solution. */
        void extendReplyMenu(QMenu& menu, const QModelIndex& index);

        /** @return Whether this account may mark the open post's solution and change its tags: its author, or a moderator. */
        bool mayManagePost(const synapsys::model::Message& post) const;

        /** @return A tag's name, by its id; empty for one the forum has not. */
        QString tagName(const QString& id) const;

        /** @brief A request, sent if connected. */
        void send(quint32 magic, const QJsonObject& request);

        ChatPage*               page_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;
        ThreadController*       threadController_;
        ComposerController*     composer_;
        ui::IUserPrompts*       prompts_;

        SidePanel* panel_ = nullptr;
        QTimer*    refresh_ = nullptr;

        /** @brief The forum shown, and what is known of it. */
        QString channel_;
        synapsys::model::forum::SettingsText settings_;
        qint64 posts_ = 0;
        qint64 solved_ = 0;
        bool settingsKnown_ = false;
        /** @brief The posts the list shows, as sent, by id. */
        QHash<QString, synapsys::model::Message> shown_;
        /** @brief Who wrote in the post open. */
        QStringList participants_;

        /** @brief The files being uploaded, and the post waiting for them. */
        ComposerAttachments* files_ = nullptr;
        QString pendingChannel_, pendingTitle_, pendingBody_;
        QStringList pendingTags_;
        bool pending_ = false;
    };

}
