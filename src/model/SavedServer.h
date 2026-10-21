/**
 * @file SavedServer.h
 * @brief A user's saved server connection entry.
 * @author SashexSRB
 */

#pragma once

#include <QString>

namespace synapsys::model {
    /**
     * @struct SavedServer
     * @brief One entry in the client's server list, as stored on disk.
     */
    struct SavedServer {
        QString id;         ///< Stable identifier, also the key into the trust store.
        QString name;       ///< Display name, as the server announced it.
        QString host;       ///< Hostname or address to connect to.
        quint16 port = 0;   ///< Port to connect to; 0 looks it up in DNS, or takes the default, each time.
        QString iconBase64; ///< Server icon as base64, empty if it has none.
        int apoptosis = -1; ///< Whether its Apoptosis Codes were armed at the last handshake: 1, 0, or -1 not known yet.
    };
}
