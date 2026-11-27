/**
 * @file ChannelSource.h
 * @brief A channel as the channel views see it, whoever serves it.
 * @author SashexSRB
 */
#pragma once

#include <QObject>

#include "src/controllers/sources/ChannelAction.h"
#include "src/controllers/sources/MessageSource.h"
#include "src/controllers/sources/PinSource.h"
#include "src/controllers/sources/ThreadSource.h"
#include "src/model/Place.h"

namespace synapsys::controller {

    class MemberSource;
    class SearchSource;

    /** Where a channel's views get what they show and ask what they may do. */
    class ChannelSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** @return The channel it serves. */
        virtual model::Place place() const = 0;

        /** @return Whether the user may do @p action here right now. */
        virtual bool can(ChannelAction action) const = 0;

        /** @return Its messages, to send and page through; nullptr for a channel that keeps none here. */
        virtual MessageSource* messages() const { return nullptr; }

        /** @return Its pinned messages; nullptr for a channel that has none (a call, a page of its own). */
        virtual PinSource* pins() const { return nullptr; }

        /** @return Its threads list; nullptr for a channel that lists none. */
        virtual ThreadSource* threads() const { return nullptr; }

        /** @return Its own members list and search; nullptr where this server's show. */
        virtual MemberSource* members() const { return nullptr; }
        virtual SearchSource* search() const { return nullptr; }

    signals:
        /** @brief What can() answers may have changed. */
        void rightsChanged();
    };

}
