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
#include "src/ui/components/elements/Forum/ForumView.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QModelIndex>
#include <QObject>
#include <QPair>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

class ChatPage;
class ForumPostDialog;
class ForumPostPickDialog;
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

        /** @brief One post of the list, as its row shows it. */
        ForumView::Row rowOf(const synapsys::model::Message& sealed) const;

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

        /** @brief A post's menu in the list: open it, pin it, delete it, and moderate it. */
        void showPostMenu(const QString& postId, const QPoint& globalPos);

        /** @brief What may be done to @p post: open it, pin it, lock it, close it as a duplicate, merge it, delete it. */
        void postMenu(const synapsys::model::Message& post, const QPoint& globalPos, bool open);

        /** @brief Another post of the forum to pick, for @p magic (MAGIC_FORUM_DUPLICATE or MAGIC_FORUM_MERGE) done to @p post. */
        void pickPost(const synapsys::model::Message& post, quint32 magic);

        /** @brief A page of the forum's posts, for the picker, if it is what it asked for. */
        void pickerPage(const QJsonObject& page);

        /** @brief Posts like the title being typed, for the new post's dialog. */
        void showSimilar(const QJsonObject& answer);

        /** @brief Votes for an answer of the post open, or takes the vote back. */
        void vote(const QModelIndex& index);

        /** @brief How the answers of the post open are ordered, picked from a menu at @p globalRect. */
        void chooseAnswerOrder(const QRect& globalRect);

        /** @brief Whether the post open shows its menu button: there is something this account may do to it. */
        void refreshPostMenu();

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
        QString wantedPost_;     ///< A post asked for before its forum was open: opened once it is.
        synapsys::model::forum::SettingsText settings_;
        qint64 posts_ = 0;
        qint64 solved_ = 0;
        bool settingsKnown_ = false;
        /** @brief The posts the list shows, as sent, by id. */
        QHash<QString, synapsys::model::Message> shown_;
        /** @brief Posts asked for to be opened: their answer opens them; an answer to a refresh only updates a post still open. */
        QSet<QString> openAsks_;
        /** @brief Who wrote in the post open. */
        QStringList participants_;

        /** @brief Whether the forum is in question and answer mode. */
        bool qa_ = false;

        /** @brief The picker open, the post it acts on, and what it does. */
        QPointer<ForumPostPickDialog> picker_;
        QString pickerPost_;
        quint32 pickerMagic_ = 0;

        /** @brief The new post's dialog while it is open, and what was typed in it before Open left it. */
        QPointer<ForumPostDialog> writing_;
        struct Draft {
            QString channel, title, body;
            QStringList tags;
        };
        Draft draft_;

        /** @brief The post a merge moves into: opened once it is done. */
        QString mergeInto_;

        /** @brief The files being uploaded, and the post waiting for them. */
        ComposerAttachments* files_ = nullptr;
        QString pendingChannel_, pendingTitle_, pendingBody_;
        QStringList pendingTags_;
        bool pending_ = false;
    };

}
