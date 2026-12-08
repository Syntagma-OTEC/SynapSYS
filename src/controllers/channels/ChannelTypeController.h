/**
 * @file ChannelTypeController.h
 * @brief What every channel type's controller shares: whether its channel is open, and noticing when that changes.
 * @author SashexSRB
 */

#pragma once

#include "ControllerContext.h"
#include "src/controllers/sources/ChannelAction.h"
#include "src/model/ChannelType.h"

#include <QObject>

namespace synapsys::controller {

    /** @brief A channel type's controller: its page, panel and bar buttons while a channel of its type is open. */
    class ChannelTypeController : public QObject {
        Q_OBJECT

    public:
        /** @return Whether a channel of its type is open: not a DM, not a thread, the page still there. */
        bool isOpen() const;

        /** @return Whether its channel is open and the user may do @p action in it now. */
        bool may(ChannelAction action) const;

    protected:
        /** @brief For channels of @p type; @p owner names its buttons on the channel bar. */
        ChannelTypeController(const ControllerContext& context, model::ChannelType type, const char* owner, QObject* parent);

        /** @brief Calls refreshPlace() after every change of channel, DM or permissions, once the bar has followed. */
        void watchPlace();

        /** @brief Follows what is open: placeChanged() while it is its type; else its bar buttons go, then placeLeft(). */
        void refreshPlace();

        /** @brief A channel of its type is open: its page, panel and buttons come or follow the permissions. */
        virtual void placeChanged() = 0;

        /** @brief None is open any more: what it held for the one that was is let go. */
        virtual void placeLeft() {}

        /** @return The name its buttons on the channel bar carry. */
        const char* owner() const { return owner_; }

        ControllerContext context_;

    private:
        model::ChannelType type_;
        const char* owner_;
    };
}
