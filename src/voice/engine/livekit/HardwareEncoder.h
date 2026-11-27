#pragma once

#include <QString>

namespace synapsys::voice::lk {

    /** @brief The graphics card's H.264 encoder this computer has, as LiveKit would use it: "VA-API", "NVENC", or empty for none. */
    QString hardwareEncoder();

}
