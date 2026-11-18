/**
 * @file HomeChannelSource.h
 * @brief A channel of this server as a ChannelSource: today's session and controllers, unchanged.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/sources/ChannelSource.h"

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    /**
     * @class HomeChannelSource
     * @brief One channel of this server. can() asks the session for the permission of the same name.
     */
    class HomeChannelSource : public ChannelSource {
        Q_OBJECT
    public:
        HomeChannelSource(session::ClientSession* session, quint64 channelId, QObject* parent = nullptr);

        quint64 channelId() const { return channelId_; }

        model::Place place() const override { return model::Place::channel(channelId_); }
        bool can(ChannelAction action) const override;

    private:
        session::ClientSession* session_;
        quint64 channelId_;
    };

}
