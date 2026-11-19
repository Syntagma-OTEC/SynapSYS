/**
 * @file HomePinSource.h
 * @brief This server's channel's pins: the server keeps them, gives them a page at a time and finds words among them.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/PinSource.h"
#include "src/model/Message.h"

#include <QDateTime>
#include <QJsonObject>

class QTimer;
class UiMessageModel;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelController;
    class ChannelSource;
    class MessageController;

    /**
     * @class HomePinSource
     * @brief MAGIC_PIN_LIST pages and MAGIC_SEARCH among the pins, for one channel of this server.
     */
    class HomePinSource : public PinSource {
        Q_OBJECT
    public:
        /** @brief What it asks through and names people and channels by. */
        struct Wiring {
            session::ClientSession* session = nullptr;
            network::SocketManager* socket = nullptr;
            MessageController* messages = nullptr;
            ChannelController* channels = nullptr;
            UiMessageModel* names = nullptr;
        };

        /** @param owner The channel's source, whose can() says who may pin. */
        HomePinSource(const Wiring& wiring, const ChannelSource* owner, quint64 channelId, QObject* parent = nullptr);

        bool searchable() const override { return true; }
        void open(const QString& words) override;
        void close() override { open_ = false; }
        void loadMore() override;
        MessageSource::Outcome setPinned(const QString& messageId, bool pin) override;
        void jump(const QString& messageId) override;

        /** @return Messages as the pins panel lists them (this server's channels and conversations): names from @p names. */
        static QVector<PinsPanel::Entry> entriesFor(const QList<model::Message>& messages, UiMessageModel* names);

    private:
        /** @brief Asks the server for the pins with the words; @p olderThan for the page after it. */
        void requestSearch(const QString& olderThan = QString());

        /** @brief A page of what the server found among the pins. */
        void onSearchAnswer(const QJsonObject& answer);


        /** @return Whether the user may pin and unpin here. */
        bool mayPin() const;

        Wiring w_;
        const ChannelSource* owner_;
        QString channel_;
        bool open_ = false;
        QString words_;            ///< What the list looks for; empty for all the pins.
        QDateTime nextAt_;         ///< Where the next page starts: when the last one given was pinned, and its id.
        QString nextId_;
        bool pageAsked_ = false;   ///< A next page is asked for and has not come.
        int searchRequest_ = 0;    ///< The search asked last; answers to any other are dropped.
        bool searchAppends_ = false;
        QTimer* searchRetry_ = nullptr;
        QString lastFound_;        ///< The last pin a search gave, where its next page starts.
    };
}
