/**
 * @file ChannelSources.cpp
 * @brief The source of the channel the channel views show.
 * @author SashexSRB
 */
#include "ChannelSources.h"

#include "src/controllers/sources/HomeChannelSource.h"
#include "src/session/ClientSession.h"

namespace synapsys::controller {

ChannelSources::ChannelSources(session::ClientSession* session, QObject* parent) : QObject(parent), session_(session) {}

ChannelSources::~ChannelSources() = default;

ChannelSource* ChannelSources::current() const {
    const quint64 channel = session_->currentChannelId();
    if (channel == 0) return nullptr;
    if (!home_ || home_->channelId() != channel) home_ = std::make_unique<HomeChannelSource>(session_, channel);
    return home_.get();
}

bool ChannelSources::can(ChannelAction action) const {
    const ChannelSource* source = current();
    return source && source->can(action);
}

}
