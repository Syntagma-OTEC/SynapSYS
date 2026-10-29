#include "HardwareEncoder.h"

#include <QFile>
#include <QLibrary>

#include <algorithm>

namespace synapsys::voice::lk {

    namespace {

        // libva's own values (va/va.h), so its headers are not needed to build.
        constexpr int kProfileH264ConstrainedBaseline = 13;
        constexpr int kEntrypointEncSlice = 6;
        constexpr int kEntrypointEncSliceLP = 8;

        using GetDisplayDrm = void* (*)(int);
        using SetCallback = void* (*)(void*, void*, void*);
        using Initialize = int (*)(void*, int*, int*);
        using Terminate = int (*)(void*);
        using MaxNumEntrypoints = int (*)(void*);
        using QueryConfigEntrypoints = int (*)(void*, int, int*, int*);

        /** @brief As LiveKit's VA-API check: the first render node whose driver encodes constrained-baseline H.264. */
        bool vaapiEncodesH264() {
#if defined(SYNAPSYS_LIVEKIT_VAAPI) && defined(Q_OS_LINUX)
            QLibrary va(QStringLiteral("va"), 2);
            QLibrary vaDrm(QStringLiteral("va-drm"), 2);
            if (!va.load() || !vaDrm.load()) return false;

            const auto getDisplay = reinterpret_cast<GetDisplayDrm>(vaDrm.resolve("vaGetDisplayDRM"));
            const auto setErrorCallback = reinterpret_cast<SetCallback>(va.resolve("vaSetErrorCallback"));
            const auto setInfoCallback = reinterpret_cast<SetCallback>(va.resolve("vaSetInfoCallback"));
            const auto initialize = reinterpret_cast<Initialize>(va.resolve("vaInitialize"));
            const auto terminate = reinterpret_cast<Terminate>(va.resolve("vaTerminate"));
            const auto maxEntrypoints = reinterpret_cast<MaxNumEntrypoints>(va.resolve("vaMaxNumEntrypoints"));
            const auto queryEntrypoints = reinterpret_cast<QueryConfigEntrypoints>(va.resolve("vaQueryConfigEntrypoints"));
            if (!getDisplay || !initialize || !terminate || !maxEntrypoints || !queryEntrypoints) return false;

            for (const char* path : { "/dev/dri/renderD128", "/dev/dri/renderD129" }) {
                QFile node(QString::fromLatin1(path));
                if (!node.open(QIODevice::ReadWrite | QIODevice::Unbuffered)) continue;

                void* display = getDisplay(node.handle());
                if (!display) continue;

                // libva's own messages stay out of the terminal.
                if (setErrorCallback) setErrorCallback(display, nullptr, nullptr);
                if (setInfoCallback) setInfoCallback(display, nullptr, nullptr);

                bool encodes = false;
                int major = 0;
                int minor = 0;
                if (initialize(display, &major, &minor) == 0) {
                    const int most = maxEntrypoints(display);
                    if (most > 0 && most <= 64) {
                        int entrypoints[64];
                        int count = most;
                        if (queryEntrypoints(display, kProfileH264ConstrainedBaseline, entrypoints, &count) == 0)
                            for (int i = 0; i < std::min(count, most); ++i)
                                if (entrypoints[i] == kEntrypointEncSlice || entrypoints[i] == kEntrypointEncSliceLP) encodes = true;
                    }
                }
                terminate(display);
                if (encodes) return true;
            }
#endif
            return false;
        }

        bool nvencThere() {
#if defined(SYNAPSYS_LIVEKIT_NVENC) && defined(Q_OS_LINUX)
            QLibrary cuda(QStringLiteral("cuda"), 1);
            QLibrary encode(QStringLiteral("nvidia-encode"), 1);
            return cuda.load() && encode.load();
#else
            return false;
#endif
        }

    }

    QString hardwareEncoder() {
        // LiveKit asks NVIDIA's encoder first, then VA-API.
        static const QString found = nvencThere()        ? QStringLiteral("NVENC")
                                   : vaapiEncodesH264()  ? QStringLiteral("VA-API")
                                                         : QString();
        return found;
    }

}
