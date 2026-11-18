/**
 * @file ChannelSources.h
 * @brief The source of the channel the channel views show.
 * @author SashexSRB
 */
#pragma once

#include <QObject>

#include <memory>

#include "src/controllers/sources/ChannelAction.h"

namespace synapsys::session { class ClientSession; }

namespace synapsys::controller {

    class ChannelSource;
    class HomeChannelSource;

    /**
     * @class ChannelSources
     * @brief Hands the channel views the source of the channel they show.
     *
     * That is the session's current channel. A conversation shown over it
     * leaves the channel views where they are, so the channel stays the one
     * they ask about. The source is made when first asked for after the channel
     * changed, so a view reacting to the change already gets the new one.
     */
    class ChannelSources : public QObject {
        Q_OBJECT
    public:
        explicit ChannelSources(session::ClientSession* session, QObject* parent = nullptr);
        ~ChannelSources() override;

        /** @return The source of the channel the channel views show; nullptr while none is open. */
        ChannelSource* current() const;

        /** @return Whether the user may do @p action in that channel; false while none is open. */
        bool can(ChannelAction action) const;

    private:
        session::ClientSession* session_;
        mutable std::unique_ptr<HomeChannelSource> home_;
    };

}
