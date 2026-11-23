/**
 * @file ThreadController.h
 * @brief Threads: the ones under their channels in the tree, the open one beside its channel, starting and keeping them.
 * @author SashexSRB
 *
 * The server says which threads the tree shows with the tree, and how each
 * one changes as it does. One thread at a time is open, in the right-hand
 * column, while its channel is open in the middle: its messages come and go
 * as a channel's do, under the thread's id, and its composer writes there.
 * A message that started one carries a chip under it that opens it.
 *
 * Nothing a thread says is taken on trust: a thread is kept only under a
 * channel the tree carries, what may be done in it is what its channel
 * allows, and its name is cut to the longest a name may be.
 */

#pragma once

#include "src/controllers/channels/ControllerContext.h"

#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/SourceBinding.h"
#include "src/controllers/sources/ThreadSource.h"
#include "src/model/Message.h"
#include "src/model/RosterMember.h"
#include "src/model/Thread.h"
#include "src/ui/components/elements/Threads/ThreadAudience.h"

#include <optional>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

class ChatPage;
class QModelIndex;
class QStandardItem;
class QTimer;
class ThreadListPanel;
class ThreadPanel;
class ThreadToForumDialog;
class UiMessageDelegate;
class UiMessageModel;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }
namespace synapsys::ui { class IUserPrompts; }

namespace synapsys::controller {

    class ChannelController;
    class ComposerController;
    class MessageController;
    class UiController;

    /**
     * @class ThreadController
     * @brief Drives the thread panel, the threads in the channel tree, the threads list and the chips.
     */
    class ThreadController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the controller and binds the panel's message list.
         * @param page The chat page, for its thread panel, its controls and its tree.
         * @param uiController The message lists and the context menu's requests.
         * @param messageController The server's answers and what it says changed.
         * @param socketManager The connection to the server.
         * @param session What is open, and what may be done there.
         * @param channelController The tree's thread rows, as they are clicked.
         * @param prompts How the user is told something did not work.
         * @param parent Qt parent object.
         */
        ThreadController(const ControllerContext& context, QObject* parent = nullptr);

        /** @brief Connects everything. Call once, after setComposer(). */
        void connectSignals();

        /** @brief The composer writing in the open thread; see AppController. */
        void setComposer(ComposerController* composer) { composer_ = composer; }

        /** @return The open thread's messages. */
        UiMessageModel* model() const { return model_; }

        /** @return The open thread; 0 for none. */
        quint64 openThreadId() const { return open_; }

        /** @return Whether the thread open is a forum post's, in the middle. */
        bool forumOpen() const { return open_ != 0 && forum_; }

        /** @return The forum post open, as known; empty while none is. */
        const synapsys::model::Message& forumPost() const { return lead_; }

        /** @return What is known of the thread with @p id; an empty one for none. */
        synapsys::model::Thread knownThread(quint64 id) const { return threads_.value(id); }

        /** @return The channel the open thread belongs to; 0 for none. */
        quint64 openParentId() const;

    public slots:
        /**
         * @brief Opens a thread beside its channel, opening the channel first if another is open.
         * @param threadId The thread; one not known is looked up in the open channel first.
         */
        void open(const QString& threadId);

        /**
         * @brief Opens a thread at one of its messages, as a search found it.
         * @param thread The thread, as the server sent it.
         * @param messageId The message.
         */
        void openAt(const synapsys::model::Thread& thread, const QString& messageId);

        /** @brief Closes the open thread; the members list comes back. */
        void close();

        /**
         * @brief Asks for a name, then starts a thread from a message of the open channel.
         * @param index The message, in the channel's list.
         */
        void startFromMessage(const QModelIndex& index);

        /** @brief Asks for a name, then starts a thread in the open channel from nothing. */
        void startNew();

        /** @brief Lists the open channel's threads, under the controls. */
        void showList();

        /**
         * @brief Opens a post's comments: its thread, started now, named after the post, if it has none yet.
         * @param index The post, in the channel's list.
         */
        void commentOn(const QModelIndex& index);

        /**
         * @brief Opens a message's comments by its id: its thread, or one started now, named @p title.
         * @param messageId The message, in the open channel.
         * @param threadId Its thread; empty if it has none yet.
         * @param title What a new thread is called.
         */
        void commentOnMessage(const QString& messageId, const QString& threadId, const QString& title);

        /**
         * @brief Opens a forum post's replies in the middle, with the post at their top.
         * @param thread Its thread.
         * @param post Its message, as the server sent it.
         */
        void openForumPost(const synapsys::model::Thread& thread, const synapsys::model::Message& post);

        /** @brief The forum post open, as it stands now: its words, its tags, its solution. */
        void updateForumPost(const synapsys::model::Message& post);

    public:
        /**
         * @brief Whether the forum open is in question and answer mode: a post's replies are then
         *        answers, all of them loaded (up to model::forum::kMaxOrderedAnswers) and put in order,
         *        the accepted one first. Changed while a post is open, its replies come again.
         */
        void setForumAnswers(bool on);

        /** @brief How a question's answers are ordered. */
        enum class AnswerOrder { Votes, Newest };

        /** @brief Orders the answers of the post open, and those of the next. */
        void setAnswerOrder(AnswerOrder order);

        /** @return How answers are ordered. */
        AnswerOrder answerOrder() const { return order_; }

        /** @brief A reply's votes as they stand now; whether this account's is among them, when known. */
        void setAnswerVotes(const QString& replyId, int votes, std::optional<bool> voted);

    signals:
        /** @brief A thread opened, or the one open closed. */
        void openChanged();

        /** @brief A forum thread opened without its post: it is wanted, by its message's id. */
        void forumPostWanted(const QString& postId);

        /** @brief A message elsewhere is wanted: a thread's forum post, in its forum. */
        void messageWanted(const QString& channelId, const QString& messageId);


    private:


        const ControllerContext context_;

        /** @brief Takes in the threads the tree carries, and puts them under their channels. */
        void onTreeLoaded(const QJsonArray& tree);

        /** @brief Takes in a thread as the server sent it; false for one under no channel the tree carries. */
        bool remember(const synapsys::model::Thread& thread);

        /** @brief Shows a thread under its channel while the tree shows it to this account, or takes it away. */
        void syncTreeRow(const synapsys::model::Thread& thread);

        /** @brief Takes a thread's row out of the tree, never leaving it the row in use. */
        void removeTreeRow(quint64 threadId);

        /** @return The tree's row for a channel; null for one it does not carry. */
        QStandardItem* channelItem(quint64 channelId) const;

        /** @brief Opens a channel by selecting it in the tree; false if the tree does not carry it. */
        bool selectChannel(quint64 channelId);

        /** @brief Says in the panel which thread is open, and how many follow it. */
        void refreshHeader();

        /** @brief Applies what the account may do in the open thread to its composer and list. */
        void applyPermissions();

        /** @brief Asks for a page of the open thread's history: the newest, or the one before the oldest shown. */
        void requestHistory(bool older);

        /** @brief Decrypts a page for the panel, leaving out what has nothing to show. */
        QList<synapsys::model::Message> forDisplay(const QVector<synapsys::model::Message>& messages) const;

        /** @brief Scrolls to the message a jump looks for, or pages back for it. */
        void continueJump();

        /** @brief Puts a forum post at the top of its replies, once the first of them are in. */
        void showLead();

        /** @brief Opens the open thread's menu: follow, rename, delete. */
        void showMenu();

        /** @brief Asks for a name, then sends the request to start a thread. */
        void askAndStart(const QString& messageId, const QString& suggestion);

        /** @brief Notes the threads that rows @p first to @p last (-1: the end) of the open channel started and that are not known. */
        void collectUnknownThreads(int first, int last);

        /** @brief Asks the server, once each, about the threads noted. */
        void sendUnknownThreads();

        /** @brief Asks about every thread the open channel's messages started that is not known. */
        void lookUpUnknownThreads();

        /** @brief Notes the messages that replies in rows @p first to @p last of the open thread answer and that are not loaded. */
        void collectReplyParents(int first, int last);

        /** @brief Asks the server for the reply parents noted. */
        void sendReplyParents();

        /** @brief A thread request, sent if connected. */
        void send(quint32 magic, const QJsonObject& request);
        ComposerController*       composer_ = nullptr;

        ThreadPanel*       panel_ = nullptr;
        UiMessageModel*    model_ = nullptr;
        UiMessageDelegate* delegate_ = nullptr;

        /** @brief Every thread known, by id: those the tree carries, and those met since. */
        QHash<quint64, synapsys::model::Thread> threads_;

        /** @brief The open thread; 0 for none. */
        quint64 open_ = 0;
        /** @brief Whether the thread open is a forum post's, and the post; whether its first reply is in. */
        bool forum_ = false;
        synapsys::model::Message lead_;
        bool startReached_ = false;

        /** @brief Whether older history may be left, and whether a page of it is on its way. */
        bool hasOlder_ = false;
        bool loadingOlder_ = false;

        /** @brief Question and answer mode, how its answers go, and whether those of the post open are all in, in order. */
        bool answers_ = false;
        AnswerOrder order_ = AnswerOrder::Votes;
        bool ordered_ = false;

        /** @return Whether the post open is a question whose answers are put in order. */
        bool answering() const { return forum_ && answers_; }

        /** @brief Loads the next older page of a question's answers, or, with all of them in, puts them in order. */
        void continueAnswers();

        /** @brief Puts the answers in order under the post: the accepted one, then by votes or newest first. */
        void orderAnswers(bool keepScroll);

        /** @brief What the line under the post says of the order. */
        void showAnswerOrder();

        /** @brief A thread to open once the server has said what it is; 0 for none. */
        quint64 pendingOpen_ = 0;

        /** @brief The message a jump looks for in the open thread, and how many pages back it may still go. */
        QString jumpTo_;
        int     jumpPages_ = 0;

        /** @brief Threads already asked about by id: each is asked about once. */
        QSet<quint64> askedById_;

        /** @brief Thread ids found in the rows that came in and not asked about yet. */
        QSet<quint64> unknownIds_;

        /** @brief True while a look-up of unknown threads waits for the event loop. */
        bool lookupScheduled_ = false;

        /** @brief Reply parents already asked for in the open thread, and whether a look-up waits for the event loop. */
        QSet<QString> requestedRefs_;
        QSet<QString> unknownRefs_;
        bool refsScheduled_ = false;

        /** @brief Turns the open thread into a forum post, after asking which forum and tags. */
        void askToForum();

        /** @brief The thread being turned into a forum post, asked about. */
        QPointer<ThreadToForumDialog> toForum_;

        /** @brief Shows a private thread's people, for its starter or a moderator to change, or one put in it to leave. */
        void showPeople();

        /** @return The server's members who can be put in a private thread, by name. */
        QVector<ThreadAudienceChips::Person> people() const;

        /** @return Whether this account may change who is in @p thread: its starter, or one who manages private threads there. */
        bool mayChangePeople(const synapsys::model::Thread& thread) const;

        /** @brief Forgets a thread this account no longer sees, keeping only that its first message started one. */
        void hide(const synapsys::model::Thread& thread);

        /** @brief Who is on the server, for putting in a private thread: id to name and username. */
        QHash<quint64, ThreadAudienceChips::Person> roster_;

        /** @brief Private threads this account is not in, known only to be there: id to channel. */
        QHash<quint64, quint64> hidden_;

        /** @brief The threads list, and the source it shows. */
        ThreadListPanel* list_ = nullptr;
        SourceBinding<ThreadSource> listened_;

        /** @return The open channel's threads list; nullptr where there is none. */
        ThreadSource* threads() const;

        /** @brief The list follows @p source's pages; the one it followed is closed. */
        void listen(ThreadSource* source);

        /** @brief Puts the threads list away. */
        void closeList();

        /** @brief The place's threads, for a thread the source opens itself (a hub's): shown in the panel as one of ours. */
        void follow(ThreadSource* source);
        void showOpened();
        void hideOpened();
        SourceBinding<ThreadSource> opened_;
        bool openedShown_ = false;

        /** @brief Ends the highlight on a message jumped to; takes threads gone quiet off the tree. */
        QTimer* quietTimer_ = nullptr;
    };

}
