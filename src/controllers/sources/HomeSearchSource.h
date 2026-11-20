/**
 * @file HomeSearchSource.h
 * @brief This server's channels searched by the server, which reads them anyway and keeps an index of them; only
 *        channels the account may read are searched, whatever is asked.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/SearchSource.h"
#include "src/model/Thread.h"

#include <QHash>
#include <QJsonObject>

class QTimer;

namespace synapsys::session { class ClientSession; }
namespace synapsys::network { class SocketManager; }

namespace synapsys::controller {

    class ChannelController;
    class MessageController;
    class UiController;

    /**
     * @class HomeSearchSource
     * @brief Asks the server a page at a time; a result in a thread opens the thread at it.
     */
    class HomeSearchSource : public SearchSource {
        Q_OBJECT
    public:
        HomeSearchSource(UiController* ui, MessageController* messages, network::SocketManager* socket, session::ClientSession* session,
                         ChannelController* channels, QObject* parent = nullptr);

        QString placeholder() const override;
        QString placeKey() const override { return QString(); }
        utils::SearchNames names() const override;
        Offer offer() const override;
        void run(const utils::SearchQuery& query) override;
        void loadMore() override;
        void activate(const SearchPanel::Result& result) override;
        void stop() override;

    signals:
        /** @brief A result in a thread was chosen: the thread opens at it. */
        void threadMessageRequested(const synapsys::model::Thread& thread, const QString& messageId);

    private:
        /** @brief Asks the server for a page; @p olderThan is the last shown, for the next one. */
        void ask(const QString& olderThan);

        void onAnswer(const QJsonObject& answer);

        UiController* ui_;
        MessageController* messages_;
        network::SocketManager* socket_;
        session::ClientSession* session_;
        ChannelController* channels_;
        QTimer* retry_ = nullptr;

        int requestId_ = 0;             ///< The latest request; answers to any other are stale.
        bool active_ = false;           ///< run() until stop().
        bool appending_ = false;        ///< The request on its way adds a page rather than starting over.
        utils::SearchQuery query_;
        QString lastId_;                ///< The last result shown, for the next page.
        QHash<QString, synapsys::model::Thread> resultThreads_;   ///< The threads among the results' places, by id.
    };
}
