/**
 * @file HomeMessageSource.h
 * @brief A channel of this server's messages, through today's controllers.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/sources/MessageSource.h"

namespace synapsys::network { class SocketManager; }
namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelController;

    /** Sends through the socket, sealed with the channel's key; edits, takes down and pages through ChannelController. */
    class HomeMessageSource : public MessageSource {
        Q_OBJECT
    public:
        HomeMessageSource(session::ClientSession* session, network::SocketManager* socket, ChannelController* channels,
                          QObject* parent = nullptr);

        Outcome send(const QString& channelId, const QString& content, const QList<ComposerAttachments*>& trays) override;
        Outcome edit(const QString& messageId, const QString& channelId, const QString& content) override;
        Outcome remove(const QString& messageId, const QString& channelId) override;
        Outcome react(const QString& messageId, const QString& key, bool on) override;
        void loadOlder() override;

    private:
        session::ClientSession* session_;
        network::SocketManager* socket_;
        ChannelController* channels_;
    };

}
