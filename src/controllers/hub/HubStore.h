/**
 * @file HubStore.h
 * @brief What the client keeps of Plexus Hubs on this device (17g-5): the last post read in each hub channel (D10)
 *        and the acts still waiting to send (D12), sealed under the account's master key like the DM send states.
 *
 * Nothing of a hub's history is kept here: the host holds it, and the client asks for it each time.
 * @author SashexSRB
 */

#pragma once

#include "src/controllers/hub/HubWire.h"

#include <QHash>
#include <QString>
#include <QVector>

namespace synapsys::controller::hub {

    /**
     * @class HubStore
     * @brief Reads and writes the account's hub file: hub_<account>.json.
     */
    class HubStore {
    public:
        /** @brief What the file holds. */
        struct Contents {
            QHash<QString, qint64> reads;             ///< hubwire::channelKey() -> last seq read.
            QVector<hubwire::WaitingOp> waiting;      ///< Oldest first.
            QVector<hubwire::WaitingOp> unsend;       ///< Taken back while offline: HUB_UNSEND once connected (hostFp, hub, opId).
        };

        /** @return The file of @p accountId; empty when the id is not shaped like one. */
        static QString pathFor(const QString& accountId);

        /**
         * @brief Reads the file.
         * @return What it holds; empty when there is none, or it does not open under @p masterKey.
         */
        static Contents load(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief Writes the file, sealed under @p masterKey.
         * @return false when it could not be written.
         */
        static bool save(const QString& accountId, const QByteArray& masterKey, const Contents& contents);
    };
}
