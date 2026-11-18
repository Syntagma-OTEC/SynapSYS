/**
 * @file ChannelSource.h
 * @brief A channel as the channel views see it, whoever serves it.
 * @author SashexSRB
 *
 * A view asks a source two questions. Is a capability here: its getter returns
 * one, or nullptr when the channel has none. May I do it now: can(). A home
 * channel and a hub channel answer both in their own way, and the views stay
 * the same. The capabilities (messages, threads, pins, members, search, calls)
 * arrive with the views that use them; a message then goes composer →
 * MessageTarget → MessageSource → socket.
 */
#pragma once

#include <QObject>

#include "src/controllers/sources/ChannelAction.h"
#include "src/model/Place.h"

namespace synapsys::controller {

    /**
     * @class ChannelSource
     * @brief Where a channel's views get what they show and ask what they may do.
     */
    class ChannelSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** @return The channel it serves. */
        virtual model::Place place() const = 0;

        /** @return Whether the user may do @p action here right now. */
        virtual bool can(ChannelAction action) const = 0;

    signals:
        /** @brief What can() answers may have changed. */
        void rightsChanged();
    };

}
