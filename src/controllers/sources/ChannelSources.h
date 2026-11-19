/**
 * @file ChannelSources.h
 * @brief The source of the channel the channel views show.
 * @author SashexSRB
 */
#pragma once

#include <QObject>

#include <memory>

#include "src/controllers/sources/ChannelAction.h"
#include "src/controllers/sources/HomePinSource.h"

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelController;
    class ChannelSource;
    class HomeChannelSource;
    class HubChannelSource;
    class HubController;

    /**
     * @class ChannelSources
     * @brief Hands the channel views the source of the channel they show.
     *
     * That is the session's current channel, or the hub channel open instead.
     * A conversation shown over a channel leaves the channel views where they
     * are, so the channel stays the one they ask about. The source is made when
     * first asked for after the place changed, so a view reacting to the change
     * already gets the new one.
     */
    class ChannelSources : public QObject {
        Q_OBJECT
    public:
        ChannelSources(session::ClientSession* session, HubController* hubs, QObject* parent = nullptr);
        ~ChannelSources() override;

        /** @brief What a channel of this server sends and pages through; until then its source keeps no messages. */
        void setHome(network::SocketManager* socket, ChannelController* channels);

        /** @brief What a channel of this server lists its pins through (HomePinSource). */
        void setHomePins(MessageController* messages, UiMessageModel* names);

        /** @brief A hub channel's pins (HubUiController's). */
        void setHubPins(PinSource* pins);

        /** @return The source of the channel the channel views show; nullptr while none is open. */
        ChannelSource* current() const;

        /** @return Whether the user may do @p action in that channel; false while none is open. */
        bool can(ChannelAction action) const;

    private:
        session::ClientSession* session_;
        HubController* hubs_;
        network::SocketManager* socket_ = nullptr;
        ChannelController* channels_ = nullptr;
        mutable std::unique_ptr<HomeChannelSource> home_;
        mutable std::unique_ptr<HubChannelSource> hub_;
        HomePinSource::Wiring pinWiring_;   ///< See setHomePins().
        PinSource* hubPins_ = nullptr;      ///< See setHubPins().
    };

}
