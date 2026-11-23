/**
 * @file ChannelSources.h
 * @brief The source of the channel the channel views show.
 * @author SashexSRB
 */
#pragma once

#include <QObject>
#include <QPointer>

#include <memory>

#include "src/controllers/sources/ChannelAction.h"
#include "src/controllers/sources/HomePinSource.h"
#include "src/model/Place.h"

class UiMessageModel;

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class CallSource;
    class ChannelController;
    class ChannelSource;
    class HomeChannelSource;
    class HubChannelSource;
    class HubController;
    class MemberSource;
    class SearchSource;
    class VoiceController;

    /** Hands the channel views the source of the channel they show. */
    class ChannelSources : public QObject {
        Q_OBJECT
    public:
        ChannelSources(session::ClientSession* session, HubController* hubs, QObject* parent = nullptr);
        ~ChannelSources() override;

        /** @brief What a channel of this server sends and pages through; until then its source keeps no messages. */
        void setHome(network::SocketManager* socket, ChannelController* channels);

        /** @brief What a channel of this server lists its pins and threads through. */
        void setHomeWiring(const ControllerContext& wiring);

        struct HubLists {
            PinSource* pins = nullptr;
            MessageSource* messages = nullptr;
            UiMessageModel* replies = nullptr;   ///< The open thread's rows of those posts.
            MemberSource* members = nullptr;
            SearchSource* search = nullptr;
        };

        void setHubLists(const HubLists& lists);

        /** @return The source of the channel the channel views show; nullptr while none is open. */
        ChannelSource* current() const;

        /** @return Whether the user may do @p action in that channel; false while none is open. */
        bool can(ChannelAction action) const;

        /** @brief The calls of this server's channels and of hub channels; their changes come out as callsChanged(). */
        void setHomeCalls(CallSource* calls, VoiceController* voice);
        void setHubCalls(CallSource* calls);

        /** @return The source of @p place's call; nullptr for a place without one. */
        CallSource* calls(const model::Place& place) const;

        /** @return The place whose call this device is in; invalid outside a call and in a conversation's. */
        model::Place myCall() const;

    signals:
        void callsChanged();

    private:
        session::ClientSession* session_;
        HubController* hubs_;
        network::SocketManager* socket_ = nullptr;
        ChannelController* channels_ = nullptr;
        mutable std::unique_ptr<HomeChannelSource> home_;
        mutable std::unique_ptr<HubChannelSource> hub_;
        ControllerContext wiring_;   ///< See setHomeWiring().
        HubLists hubLists_;
        QPointer<CallSource> homeCalls_;
        QPointer<CallSource> hubCalls_;
        VoiceController* voice_ = nullptr;
    };

}
