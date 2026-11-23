/**
 * @file ChannelUnreadController.h
 * @brief Which channels have something new, and how often they name you.
 * @author SashexSRB
 *
 * The positions are kept by ReadStateStore on this machine. At login they go
 * to the server in one query it answers and forgets; the answer is decrypted
 * and counted here, which is the only place mentions can be seen at all.
 * While logged in, every channel message that arrives updates the counts,
 * and the open channel is marked read as long as the window is in front.
 *
 * Opening a channel also places the "new messages" line: above the oldest
 * message from someone else that is newer than where the channel was last
 * read, looked for in the history as it pages in.
 */

#pragma once

#include <QHash>
#include <QSet>
#include <QJsonArray>
#include <QObject>
#include <QString>
#include <memory>

#include "src/model/Message.h"
#include "src/model/User.h"

class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; class ReadStateStore; }

QT_BEGIN_NAMESPACE
namespace Ui { class ChatPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

    class MessageController;
    class UiController;

    /**
     * @class ChannelUnreadController
     * @brief Keeps the channel list's bold names and mention pills up to date.
     */
    class ChannelUnreadController : public QObject {
        Q_OBJECT
    public:
        /**
         * @brief Builds the controller.
         * @param ui Qt Designer UI pointer for direct widget access.
         * @param uiController Owns the channel and message models.
         * @param messageController Parses server frames and emits application events.
         * @param socketManager The connection to the server.
         * @param session The per-login session state.
         * @param parent Qt parent object.
         */
        ChannelUnreadController(Ui::ChatPage*         ui,
                                UiController*           uiController,
                                MessageController*      messageController,
                                network::SocketManager* socketManager,
                                session::ClientSession* session,
                                QObject*                parent = nullptr);

        /** @brief Destroys the controller, saving any position not yet written. */
        ~ChannelUnreadController() override;

        /** @brief Connects to the models and the message controller. Call once. */
        void connectSignals();

    public slots:
        /** @brief Saves and forgets everything, at logout. */
        void reset();

        /**
         * @brief Reads the positions from disk again, dropping what is held unsaved.
         *
         * For a device a link just brought the account's positions to: what
         * it held of its own would otherwise be written over them.
         */
        void reloadFromDisk();

        /** @brief Marks the open channel read up to its newest loaded message. */
        void markCurrentChannelRead();

        /**
         * @brief Marks channels read up to their newest message, by hand: one, a category's, or the server's.
         * @param channelIds The channels; ones not in the list are passed over.
         */
        void markChannelsRead(const QStringList& channelIds);

        /**
         * @brief Calls a channel unread again from a message on.
         *
         * Its position moves back to just before the message, and the server is
         * asked what is unread from there, mentions and all. Left open, the
         * channel stays unread until it is left or something is written in it.
         *
         * @param channelId The channel.
         * @param messageId The first message to call unread.
         */
        void markUnreadFrom(const QString& channelId, const QString& messageId);

        /** @return Every channel's read position, by channel id (the sync log keeps them in step). */
        QHash<QString, QString> readPositions() const;

        /**
         * @brief Another device read further: the position moves on (never back) and the server is asked again.
         * @return Whether it moved.
         */
        bool applySyncedRead(const QString& channelId, const QString& messageId);

    private slots:
        /**
         * @brief Opens the positions saved for the account that logged in.
         * @param user The account.
         */
        void onLoggedIn(const synapsys::model::User& user);

        /**
         * @brief Asks what arrived in every channel since it was last read.
         * @param structure Categories with their channels, as the server sent them.
         */
        void onChannelsLoaded(const QJsonArray& structure);

        /**
         * @brief Counts what the unread query found.
         * @param channels Per channel: channelId, newestId, messages, more.
         */
        void onUnreadStateReceived(const QJsonArray& channels);

        /**
         * @brief Counts one live message, or marks it read if its channel is on screen.
         * @param message The message, still encrypted.
         */
        void onChannelMessageArrived(const synapsys::model::Message& message);

        /**
         * @brief Notes where a channel just opened was last read, for its "new messages" line.
         * @param channelId The channel, 0 for none or a conversation.
         */
        void onCurrentChannelChanged(quint64 channelId);

        /**
         * @brief Looks for the first unread message in a page of the open channel's history.
         * @param channelId The channel the page is from.
         * @param page The messages, still encrypted.
         * @param hasMore Whether older history is left.
         */
        void placeNewMessagesLine(const QString& channelId, const QVector<synapsys::model::Message>& page, bool hasMore);

    signals:
        /**
         * @brief Whether any channel has something unread, after each change to what is unread.
         * @param any true while at least one channel shows bold in the list.
         */
        void anyUnreadChanged(bool any);

    private:
        /**
         * @struct Unread
         * @brief One channel's state.
         */
        struct Unread {
            bool unread   = false; ///< Something arrived since the last read.
            int  mentions = 0;     ///< How many of those name the logged-in account.
        };

        /**
         * @brief Whether a channel is being looked at right now.
         * @param channelId The channel.
         * @return true if it is open and the window is in front.
         */
        bool isBeingRead(const QString& channelId) const;

        /**
         * @brief Whether a message names the logged-in account.
         * @param message The message, still encrypted.
         * @param live true for a message arriving now; @here only reaches
         *        those who were online for it, not the catch-up at login.
         * @return true if it does.
         */
        bool mentionsMe(const synapsys::model::Message& message, bool live) const;

        /**
         * @brief Clears a channel and moves its position.
         * @param channelId The channel.
         * @param messageId The newest message now read, empty to only clear the badge.
         */
        void markRead(const QString& channelId, const QString& messageId);

        /**
         * @brief Copies one channel's state onto its row in the channel list.
         * @param channelId The channel.
         */
        void applyToTree(const QString& channelId);

        /** @brief Copies every channel's state onto the channel list, after it is rebuilt. */
        void applyAllToTree();

        /** @brief Writes the positions shortly, once a burst of reads has settled. */
        void scheduleSave();

        Ui::ChatPage*         ui_;
        UiController*           uiController_;
        MessageController*      messageController_;
        network::SocketManager* socketManager_;
        session::ClientSession* session_;

        /** @brief State per channel id; a channel with no entry has nothing new. */
        QHash<QString, Unread> unread_;

        /**
         * @brief Channels asked about since this connection logged in.
         *
         * From then on their messages arrive as they are written, so a tree
         * sent again only needs the ones it shows for the first time. One
         * that drops out of the tree is forgotten here: nothing reached this
         * client from it meanwhile.
         */
        QSet<QString> asked_;

        /** @brief Channels asked about and not answered yet: asked again if the query is refused for the moment. */
        QSet<QString> unanswered_;

        /**
         * @brief The newest message of each channel, as far as this client knows.
         *
         * From unread answers and what arrives live. What a forum or a media
         * channel is read up to when it is looked at, as neither fills the
         * message list.
         */
        QHash<QString, QString> newest_;

        /** @brief Asks about @p channels, two hundred at a time, from where each was read up to. */
        void askUnread(const QStringList& channels);

        /** @brief This account's positions, open while logged in. */
        std::unique_ptr<network::ReadStateStore> store_;

        /** @brief The account store_ is for. */
        QString account_;

        /** @brief Debounces writes of the positions. */
        QTimer* saveTimer_ = nullptr;

        /** @brief The open channel, called unread by hand: not marked read while it stays open. */
        QString held_;

        /** @brief The open channel while its "new messages" line is still being looked for; empty otherwise. */
        QString lineChannelId_;

        /** @brief Where that channel had been read up to when it was opened. */
        quint64 lineAfter_ = 0;

        /** @brief The oldest unread message found so far, 0 for none. */
        quint64 lineCandidate_ = 0;
    };

}
