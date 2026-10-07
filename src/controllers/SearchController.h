/**
 * @file SearchController.h
 * @brief Searches the server's channels, or the open conversation, from the search panel.
 * @author SashexSRB
 *
 * Channels are searched by the server, which reads them anyway and keeps an
 * index of them; only channels the account may read are searched, whatever
 * is asked. A conversation is end-to-end encrypted and only this device can
 * read it, so it is searched here, in what is loaded, which for a
 * conversation is all of it. Both understand the same words and filters.
 *
 * A search runs a moment after typing stops, or at once on Return. While a
 * filter is being typed the panel suggests how to finish it instead.
 */

#pragma once

#include "src/ui/components/elements/Search/SearchPanel.h"
#include "src/utils/SearchQuery.h"
#include "src/model/Thread.h"

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>

class ChatPage;
class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

    class ChannelController;
    class MessageController;
    class UiController;

    /**
     * @class SearchController
     * @brief Runs searches and shows what they find.
     */
    class SearchController : public QObject {
        Q_OBJECT
    public:
        SearchController(ChatPage* page, UiController* uiController, MessageController* messageController,
                         network::SocketManager* socketManager, session::ClientSession* session,
                         ChannelController* channelController, QObject* parent = nullptr);

        /** @brief Connects the panel, its button and the server's answers. Call once. */
        void connectSignals();

    public slots:
        /** @brief Shows the search in the members list's place, with the field ready to type in. */
        void open();

        /** @brief Shows the members list again. */
        void close();

    signals:
        /**
         * @brief A result in a thread was chosen: the thread opens at it.
         * @param thread The thread, as the server sent it with the results.
         * @param messageId The message.
         */
        void threadMessageRequested(const synapsys::model::Thread& thread, const QString& messageId);

    private:
        /** @brief The query changed: suggestions while a filter is typed, a search a moment later otherwise. */
        void edited();

        /** @brief Runs the query in the field, unless it is the one already shown. */
        void run(bool force = false);

        /** @brief Asks the server for a page; @p olderThan is the last shown, for the next one. */
        void ask(const QString& olderThan);

        /** @brief Searches the open conversation, which only this device can read. */
        void runInConversation(const utils::SearchQuery& query);

        void onAnswer(const QJsonObject& answer);
        void chooseHint(int index);
        void activate(int index);
        void loadMore();

        /** @brief What can be typed next, at @p typed. */
        QVector<SearchPanel::Hint> hintsFor(const utils::TypedFilter& typed) const;

        /** @brief Who and what may be named here. */
        utils::SearchNames names() const;

        /** @brief Whether a conversation is open rather than a channel. */
        bool inConversation() const { return !openPeer().isEmpty(); }
        QString openPeer() const;

        /** @brief The field's placeholder, for where the search looks. */
        void updatePlaceholder();

        ChatPage*                page_;
        UiController*            uiController_;
        MessageController*       messageController_;
        network::SocketManager*  socketManager_;
        session::ClientSession*  session_;
        ChannelController*       channelController_;
        SearchPanel*             panel_;

        QTimer* debounce_ = nullptr;
        QTimer* retry_ = nullptr;

        /** @brief The latest request; answers to any other are stale. */
        int requestId_ = 0;
        /** @brief The query shown, with where it was run, so the same one is not run twice. */
        QString shownKey_;
        /** @brief The query whose pages are shown. */
        utils::SearchQuery query_;
        /** @brief Whether the request on its way adds a page rather than starting over. */
        bool appending_ = false;

        /** @brief The threads among the places of the results shown, by id. */
        QHash<QString, synapsys::model::Thread> resultThreads_;

        /** @brief A conversation's message, split into words once. */
        struct Words {
            QString          content;
            QSet<QString>    words;
            quint8           has = 0;
            QVector<quint64> mentions;
        };
        /** @brief The open conversation's messages, by id; kept while it stays open. */
        QHash<QString, Words> conversationWords_;
        QString conversationWordsPeer_;
        /** @brief Everything the conversation search found, newest first; shown a page at a time. */
        QVector<SearchPanel::Result> conversationFound_;
        int conversationShown_ = 0;
    };

}
