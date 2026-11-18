/**
 * @file HubChannelSource.h
 * @brief A hub's channel as a ChannelSource: what the hub's ranks allow there.
 * @author SashexSRB
 */
#pragma once

#include "src/controllers/sources/ChannelSource.h"

#include <QString>

namespace synapsys::controller {

    class HubController;

    /**
     * @class HubChannelSource
     * @brief One channel of a joined hub. can() answers from this account's rank in the hub and the channel's type.
     *
     * The host enforces the same ranks: what can() allows is what the host would take, so a view never offers what
     * would be refused. Verdicts on posts come from HubController::trust(), never from a view.
     */
    class HubChannelSource : public ChannelSource {
        Q_OBJECT
    public:
        HubChannelSource(const HubController* hubs, const QString& hubKey, const QString& channelId, QObject* parent = nullptr);

        model::Place place() const override { return model::Place::hubChannel(hubKey_, channelId_); }
        bool can(ChannelAction action) const override;

    private:
        const HubController* hubs_;
        QString hubKey_;
        QString channelId_;
    };

}
