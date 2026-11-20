/**
 * @file HomeChannelSource.h
 * @brief A channel of this server as a ChannelSource: today's session and controllers, unchanged.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/sources/HomeMessageSource.h"
#include "src/controllers/sources/HomePinSource.h"
#include "src/controllers/sources/HomeThreadSource.h"
#include "src/model/ChannelType.h"

#include <memory>

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    /** One channel of this server. */
    class HomeChannelSource : public ChannelSource {
        Q_OBJECT
    public:
        /** @brief Without @p socket and @p channels it answers can() but keeps no messages (messages() is nullptr). */
        HomeChannelSource(session::ClientSession* session, quint64 channelId, network::SocketManager* socket = nullptr,
                          ChannelController* channels = nullptr, QObject* parent = nullptr);

        /** @brief Its pins and threads, a page at a time from the server, when the channel holds messages. */
        void setWiring(const ControllerContext& wiring);

        quint64 channelId() const { return channelId_; }

        model::Place place() const override { return model::Place::channel(channelId_); }
        bool can(ChannelAction action) const override;

        /** @return The permission @p action takes in a channel of type @p type; 0 when nothing grants it there. */
        static quint64 permissionFor(ChannelAction action, model::ChannelType type);
        MessageSource* messages() const override { return messages_.get(); }
        PinSource* pins() const override { return pins_.get(); }
        ThreadSource* threads() const override { return threads_.get(); }

    private:
        session::ClientSession* session_;
        quint64 channelId_;
        std::unique_ptr<HomeMessageSource> messages_;
        std::unique_ptr<HomePinSource> pins_;
        std::unique_ptr<HomeThreadSource> threads_;
    };

}
