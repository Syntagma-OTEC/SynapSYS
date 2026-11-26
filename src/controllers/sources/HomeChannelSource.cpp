/**
 * @file HomeChannelSource.cpp
 * @brief A channel of this server as a ChannelSource.
 * @author SashexSRB
 */
#include "HomeChannelSource.h"

#include "src/model/Role.h"
#include "src/session/ClientSession.h"

namespace synapsys::controller {

quint64 HomeChannelSource::permissionFor(ChannelAction action, model::ChannelType type) {
    switch (action) {
        case ChannelAction::Post:                return model::SendMessages;
        case ChannelAction::Attach:              return model::AttachFiles;
        case ChannelAction::Pin:                 return model::PinMessages;
        case ChannelAction::ManageMessages:      return model::ManageMessages;
        case ChannelAction::CreateItems:         return model::createPermission(type);
        case ChannelAction::ManageItems:         return model::managePermission(type);
        case ChannelAction::CreateAnnouncements: return model::CreateAnnouncements;
        case ChannelAction::ManageAnnouncements: return model::ManageAnnouncements;
        case ChannelAction::ManageChannel:       return model::ManageChannels;
        case ChannelAction::Join:                return model::Connect;
        case ChannelAction::Speak:               return model::Speak;
        case ChannelAction::Camera:              return model::Camera;
        case ChannelAction::ShareScreen:         return model::ShareScreen;
        case ChannelAction::Whisper:             return model::Whisper;
        case ChannelAction::MuteMembers:         return model::MuteMembers;
        case ChannelAction::DeafenMembers:       return model::DeafenMembers;
        case ChannelAction::MoveMembers:         return model::MoveMembers;
        case ChannelAction::CreateRooms:         return model::CreateRooms;
    }
    return 0;
}

HomeChannelSource::HomeChannelSource(session::ClientSession* session, quint64 channelId, network::SocketManager* socket,
                                     ChannelController* channels, QObject* parent)
    : ChannelSource(parent), session_(session), channelId_(channelId) {
    if (socket && channels) messages_ = std::make_unique<HomeMessageSource>(session_, socket, channels);
    connect(session_, &session::ClientSession::permissionsChanged, this, &ChannelSource::rightsChanged);
}

void HomeChannelSource::setWiring(const ControllerContext& wiring) {
    // Pins and threads are messages: a channel of a kind without them has none.
    if (!wiring.socket || !wiring.messages || !wiring.channels || !wiring.ui) return;
    const model::ChannelType type = session_->channelType(channelId_);
    if (!model::holdsMessages(type)) return;
    pins_ = std::make_unique<HomePinSource>(wiring, this, channelId_);
    // A forum's posts and a media channel's items keep their threads with them, not in a list.
    if (type != model::ChannelType::Forum && type != model::ChannelType::Media)
        threads_ = std::make_unique<HomeThreadSource>(wiring, this, channelId_);
}

bool HomeChannelSource::can(ChannelAction action) const {
    const quint64 permission = permissionFor(action, session_->channelType(channelId_));
    return permission != 0 && session_->canIn(channelId_, static_cast<model::Permission>(permission));
}

}
