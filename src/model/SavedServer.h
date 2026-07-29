/**
 * @file SavedServer.h
 * @brief A user's saved server connection entry.
 * @author SashexSRB
 */

#pragma once

#include <QString>

namespace synapsys::model {
    struct SavedServer {
        QString id;
        QString name;
        QString host;
        quint16 port = 0;
        QString iconBase64;
    };
}