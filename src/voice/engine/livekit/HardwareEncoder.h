#pragma once

#include <QString>

namespace synapsys::voice::lk {

    /**
     * @brief The graphics card's H.264 encoder this computer has, as LiveKit would use it: "VA-API",
     *        "NVENC", or empty for none.
     *
     * Asked once, then remembered; the first call takes a moment (it opens the
     * graphics driver), so it is best made off the GUI thread. VA-API counts
     * only with an H.264 encode entry point (a driver that only decodes, as
     * NVIDIA's VA-API one, does not), NVENC only with NVIDIA's driver; either
     * only when the FFI library was built with it (SYNAPSYS_LIVEKIT_VAAPI,
     * SYNAPSYS_LIVEKIT_NVENC). LiveKit has both on Linux only: elsewhere this
     * is always empty.
     */
    QString hardwareEncoder();

}
