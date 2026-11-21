/**
 * @file HubChannelSource.h
 * @brief A hub's channel as a ChannelSource: what the hub's ranks allow there.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/sources/ChannelSource.h"

#include <QString>

#include <memory>

#include "src/controllers/sources/HubThreadSource.h"

namespace synapsys::controller {

    class HubController;
    class HubMessageSource;

    /** One channel of a joined hub. */
    class HubChannelSource : public ChannelSource {
        Q_OBJECT
    public:
        /** @param pins The hub's pins and @p messages its posts, shown for a channel with posts; nullptr for none. */
        HubChannelSource(HubController* hubs, const QString& hubKey, const QString& channelId, PinSource* pins = nullptr,
                         HubMessageSource* messages = nullptr, QObject* parent = nullptr);

        model::Place place() const override { return model::Place::hubChannel(hubKey_, channelId_); }
        bool can(ChannelAction action) const override;
        MessageSource* messages() const override { return messages_; }
        PinSource* pins() const override { return pins_; }
        ThreadSource* threads() const override { return threads_.get(); }

    private:
        HubController* hubs_;
        QString hubKey_;
        QString channelId_;
        MessageSource* messages_ = nullptr;
        PinSource* pins_ = nullptr;
        std::unique_ptr<HubThreadSource> threads_;
    };

}
