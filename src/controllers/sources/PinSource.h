/**
 * @file PinSource.h
 * @brief A channel's pinned messages as the pins panel lists them: this server's channel (HomePinSource), or a Plexus
 *        Hub's channel (HubUiController's). PinController shows them; a conversation's pins are its own.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/sources/MessageSource.h"
#include "src/ui/components/elements/Pins/PinsPanel.h"

#include <QObject>
#include <QString>
#include <QVector>

namespace synapsys::controller {

    /**
     * @class PinSource
     * @brief One channel's pins: asked for a page at a time, found among by words where it can, pinned and unpinned.
     */
    class PinSource : public QObject {
        Q_OBJECT
    public:
        using QObject::QObject;

        /** @brief A page of pins, newest first. */
        struct Page {
            QVector<PinsPanel::Entry> pins;
            int total = -1;          ///< How many in all, or found; -1 for not said.
            bool more = false;       ///< Another page follows.
            bool mayUnpin = false;   ///< The cross is offered.
        };

        /** @return Whether words can be looked for among its pins. */
        virtual bool searchable() const { return false; }

        /** @brief The list opened, or its words changed: the first page of the pins, or of those with @p words. */
        virtual void open(const QString& words) = 0;

        /** @brief The list closed: nothing more is wanted. */
        virtual void close() {}

        /** @brief The page after the last one given. */
        virtual void loadMore() = 0;

        /** @brief Pins or unpins a message; the outcome's warning when it could not be asked. */
        virtual MessageSource::Outcome setPinned(const QString& messageId, bool pin) = 0;

        /** @brief Goes to a pinned message in the channel's list. */
        virtual void jump(const QString& messageId) = 0;

    signals:
        /** @brief The list is on its way. */
        void loading();

        /** @brief A first page: the list is replaced. */
        void firstPage(const synapsys::controller::PinSource::Page& page);

        /** @brief A next page: added under the list. */
        void nextPage(const synapsys::controller::PinSource::Page& page);
    };
}
