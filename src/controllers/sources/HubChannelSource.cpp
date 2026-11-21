/**
 * @file HubChannelSource.cpp
 * @brief A hub's channel as a ChannelSource.
 * @author SashexSRB
 */
#include "HubChannelSource.h"

#include "src/controllers/hub/HubController.h"
#include "src/controllers/sources/HubMessageSource.h"

namespace synapsys::controller {

HubChannelSource::HubChannelSource(HubController* hubs, const QString& hubKey, const QString& channelId, PinSource* pins,
                                   HubMessageSource* messages, QObject* parent)
    : ChannelSource(parent), hubs_(hubs), hubKey_(hubKey), channelId_(channelId), messages_(messages) {
    // A call channel has no posts to pin or reply to.
    const hubwire::Channel* channel = hubs_->channel(hubKey_, channelId_);
    if (channel && !model::holdsCalls(channel->kind)) {
        pins_ = pins;
        threads_ = std::make_unique<HubThreadSource>(hubs_, hubKey_, channelId_, messages ? messages->threadRows() : nullptr);
    }
    // Ranks come with the members list and its events; a channel's type or an announcement flag with the hub.
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& hubKey) {
        if (hubKey == hubKey_) emit rightsChanged();
    });
    connect(hubs_, &HubController::hubsChanged, this, &ChannelSource::rightsChanged);
}

bool HubChannelSource::can(ChannelAction action) const {
    const hubwire::Channel* channel = hubs_->channel(hubKey_, channelId_);
    if (!channel) return false;
    const hubwire::Rank me = hubs_->myRank(hubKey_);
    const bool call = model::holdsCalls(channel->kind);

    switch (action) {
        case ChannelAction::Post:
        case ChannelAction::Attach:              return hubs_->mayPost(hubKey_, channelId_);
        case ChannelAction::Pin:                 return hubwire::mayPin(me);
        case ChannelAction::ManageMessages:      return me >= hubwire::Rank::Moderator;
        case ChannelAction::CreateAnnouncements:
        case ChannelAction::ManageAnnouncements: return channel->announcement && hubwire::mayAdminister(me);
        case ChannelAction::ManageChannel:       return hubs_->mayEditChannels(hubKey_);
        case ChannelAction::Join:
        case ChannelAction::Speak:
        case ChannelAction::Camera:
        case ChannelAction::ShareScreen:         return call;
        case ChannelAction::MuteMembers:         return call && me >= hubwire::Rank::Moderator;

        // Not in hubs: no items, whispering, deafening others, moving between rooms or rooms of one's own.
        case ChannelAction::ManageItems:
        case ChannelAction::Whisper:
        case ChannelAction::DeafenMembers:
        case ChannelAction::MoveMembers:
        case ChannelAction::CreateRooms:         return false;
    }
    return false;
}

}
