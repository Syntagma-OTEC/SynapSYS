/**
 * @file ChannelSources.cpp
 * @brief The source of the channel the channel views show.
 * @author SashexSRB
 */
#include "ChannelSources.h"

#include "src/controllers/hub/HubController.h"
#include "src/controllers/sources/CallSource.h"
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

void ChannelSources::setHomeWiring(const ControllerContext& wiring) {
    wiring_ = wiring;
    home_.reset();
}

void ChannelSources::setHubLists(PinSource* pins, HubMessageSource* messages) {
    hubPins_ = pins;
    hubMessages_ = messages;
    hub_.reset();
}

ChannelSource* ChannelSources::current() const {
    if (const quint64 channel = session_->currentChannelId(); channel != 0) {
        if (!home_ || home_->channelId() != channel) {
            home_ = std::make_unique<HomeChannelSource>(session_, channel, socket_, channels_);
            home_->setWiring(wiring_);
        }
        return home_.get();
    }

    const model::Place place = session_->currentPlace();
    if (place.kind != model::PlaceKind::HubChannel || !hubs_) return nullptr;
    if (!hub_ || hub_->place() != place) hub_ = std::make_unique<HubChannelSource>(hubs_, place.hubId, place.id, hubPins_, hubMessages_);
    return hub_.get();
}

bool ChannelSources::can(ChannelAction action) const {
    const ChannelSource* source = current();
    return source && source->can(action);
}

void ChannelSources::setHomeCalls(CallSource* calls, VoiceController* voice) {
    homeCalls_ = calls;
    voice_ = voice;
    connect(calls, &CallSource::changed, this, &ChannelSources::callsChanged);
}

void ChannelSources::setHubCalls(CallSource* calls) {
    hubCalls_ = calls;
    connect(calls, &CallSource::changed, this, &ChannelSources::callsChanged);
}

CallSource* ChannelSources::calls(const model::Place& place) const {
    if (place.kind == model::PlaceKind::Channel) {
        const model::ChannelType type = session_->channelType(place.id.toULongLong());
        return type == model::ChannelType::Voice || type == model::ChannelType::Streaming ? homeCalls_ : nullptr;
    }
    const hubwire::Channel* channel = place.kind == model::PlaceKind::HubChannel && hubs_ ? hubs_->channel(place.hubId, place.id) : nullptr;
    return channel && channel->isCall() ? hubCalls_ : nullptr;
}

model::Place ChannelSources::myCall() const {
    if (!voice_ || voice_->phase() == VoiceController::Phase::Out || voice_->dmPeer() != 0) return {};
    if (voice_->inHubCall()) return model::Place::hubChannel(voice_->hubPlace().hubKey(), voice_->hubPlace().channel);
    return model::Place::channel(voice_->channel());
}

}
