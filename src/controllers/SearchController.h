/**
 * @file SearchController.h
 * @brief The search panel: reads what is typed, suggests how to finish a filter, and shows what the open place's
 *        SearchSource finds (this server's channels, the open conversation, an open Plexus Hub).
 * @author SashexSRB
 *
 * A search runs a moment after typing stops, or at once on Return. Every place understands the same words and
 * filters; each source says which filters it offers and what it refuses.
 */

#pragma once

#include "src/controllers/sources/SearchSource.h"
#include "src/model/Thread.h"

#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QString>

class ChatPage;
class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

    class ChannelController;
    class ConversationSearchSource;
    class HomeSearchSource;
    class MessageController;
    class UiController;

    /**
     * @class SearchController
     * @brief Runs searches in the open place and shows what they find.
     */
    class SearchController : public QObject {
        Q_OBJECT
    public:
        SearchController(ChatPage* page, UiController* uiController, MessageController* messageController,
                         network::SocketManager* socketManager, session::ClientSession* session,
                         ChannelController* channelController, QObject* parent = nullptr);

        /** @brief Connects the panel, its button and the place changes. Call once. */
        void connectSignals();

        /** @brief An open hub's search (HubUiController's); nullptr without hubs. */
        void setHubSource(SearchSource* hub) { hub_ = hub; }

        /** @brief Runs what is in the field now, for the UI harness. */
        void runNow();

        /** @brief Chooses the result at @p index, as a click does; for the UI harness. */
        void activate(int index);

    public slots:
        /** @brief Shows the search in the members list's place, with the field ready to type in. */
        void open();

        /** @brief Shows the members list again. */
        void close();

    signals:
        /** @brief A result in a thread was chosen: the thread opens at it. */
        void threadMessageRequested(const synapsys::model::Thread& thread, const QString& messageId);

    private:
        /** @brief The query changed: suggestions while a filter is typed, a search a moment later otherwise. */
        void edited();

        /** @brief Runs the query in the field, unless it is the one already shown. */
        void run(bool force = false);

        void chooseHint(int index);

        /** @brief What can be typed next at @p typed, as the source offers it. */
        QVector<SearchPanel::Hint> hintsFor(const utils::TypedFilter& typed) const;

        /** @return The open place's source. */
        SearchSource* current() const;

        /** @brief Listens to the open place's source; the one left stops. */
        void follow();

        ChatPage*               page_;
        session::ClientSession* session_;
        SearchPanel*            panel_;
        HomeSearchSource*       home_ = nullptr;
        ConversationSearchSource* conversation_ = nullptr;
        SearchSource*           hub_ = nullptr;
        QPointer<SearchSource>  shown_;
        QList<QMetaObject::Connection> listening_;
        QTimer* debounce_ = nullptr;

        /** @brief The query shown, with where it was run, so the same one is not run twice. */
        QString shownKey_;
        /** @brief The query whose results are shown, for marking its words. */
        utils::SearchQuery query_;
    };

}
