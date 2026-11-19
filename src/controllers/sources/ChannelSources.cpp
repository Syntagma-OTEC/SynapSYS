/**
 * @file ChannelSources.cpp
 * @brief The source of the channel the channel views show.
 * @author SashexSRB
 */
#include "ChannelSources.h"

#include "src/controllers/sources/HomeChannelSource.h"
#include "src/controllers/sources/HubChannelSource.h"
#include "src/session/ClientSession.h"

namespace synapsys::controller {

ChannelSources::ChannelSources(session::ClientSession* session, HubController* hubs, QObject* parent)
    : QObject(parent), session_(session), hubs_(hubs) {}

ChannelSources::~ChannelSources() = default;

void ChannelSources::setHome(network::SocketManager* socket, ChannelController* channels) {
    socket_ = socket;
    channels_ = channels;
    home_.reset();
}

void ChannelSources::setHomePins(MessageController* messages, UiMessageModel* names) {
    pinWiring_ = { session_, socket_, messages, channels_, names };
    home_.reset();
}

void ChannelSources::setHubPins(PinSource* pins) {
    hubPins_ = pins;
    hub_.reset();
}

ChannelSource* ChannelSources::current() const {
    if (const quint64 channel = session_->currentChannelId(); channel != 0) {
        if (!home_ || home_->channelId() != channel) {
            home_ = std::make_unique<HomeChannelSource>(session_, channel, socket_, channels_);
            home_->setPinWiring(pinWiring_);
        }
        return home_.get();
    }

    const model::Place place = session_->currentPlace();
    if (place.kind != model::PlaceKind::HubChannel || !hubs_) return nullptr;
    if (!hub_ || hub_->place() != place) hub_ = std::make_unique<HubChannelSource>(hubs_, place.hubId, place.id, hubPins_);
    return hub_.get();
}

bool ChannelSources::can(ChannelAction action) const {
    const ChannelSource* source = current();
    return source && source->can(action);
}

}
