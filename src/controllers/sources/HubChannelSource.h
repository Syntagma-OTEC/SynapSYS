/**
 * @file HubChannelSource.h
 * @brief A hub's channel as a ChannelSource: what the hub's ranks allow there.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/sources/ChannelSource.h"

#include <QString>

#include <memory>

#include "src/controllers/sources/ChannelSources.h"
#include "src/controllers/sources/HubThreadSource.h"

namespace synapsys::controller {

    class HubController;

    /** One channel of a joined hub. */
    class HubChannelSource : public ChannelSource {
        Q_OBJECT
    public:
        /** @param lists The hub's lists; pins and threads only for a channel with posts. */
        HubChannelSource(HubController* hubs, const QString& hubKey, const QString& channelId,
                         const ChannelSources::HubLists& lists = {}, QObject* parent = nullptr);

        model::Place place() const override { return model::Place::hubChannel(hubKey_, channelId_); }
        bool can(ChannelAction action) const override;
        MessageSource* messages() const override { return lists_.messages; }
        PinSource* pins() const override { return lists_.pins; }
        ThreadSource* threads() const override { return threads_.get(); }
        MemberSource* members() const override { return lists_.members; }
        SearchSource* search() const override { return lists_.search; }

    private:
        HubController* hubs_;
        QString hubKey_;
        QString channelId_;
        ChannelSources::HubLists lists_;
        std::unique_ptr<HubThreadSource> threads_;
    };

}
