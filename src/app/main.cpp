#include "App.h"
#include "src/theme/DisplayPrefs.h"
#include "src/platform/LinkArguments.h"

#include <QLoggingCategory>

#if !defined(_WIN32)
#include <sys/resource.h>
#endif
#if defined(__linux__)
#include <sys/prctl.h>
#endif
#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {
    /**
     * @brief Keeps this process out of core files, and other processes out of it.
     *
     * The vault's master key, the DM identity and every session key live in
     * this process. A core file is a copy of all of it, written wherever the
     * system's core pattern says, often where more than this user can read
     * it. Not dumpable also means another process of the same user cannot
     * attach to read it.
     *
     * Release builds only, and not where SYNAPSYS_ALLOW_CORE_DUMPS is set, for
     * a build that is to be debugged from its crashes.
     */
    void disableCoreDumps() {
#if defined(NDEBUG) && !defined(SYNAPSYS_ALLOW_CORE_DUMPS) && !defined(_WIN32)
        rlimit none{0, 0};
        ::setrlimit(RLIMIT_CORE, &none);
#if defined(__linux__)
        ::prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
#endif
    }
}

int main(int argc, char *argv[]) {
#ifdef Q_OS_WIN
    // Before any library is loaded: one is looked for in the application's
    // folder and the system's only, never in the folder the program was
    // started from or along PATH, where anyone could have put one by the name.
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
#endif

    // First, before anything secret is in memory.
    disableCoreDumps();

    // Falling back for a character, Qt reports every installed font it passes
    // over; nothing is wrong. QT_LOGGING_RULES still turns it back on.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.text.font.db.warning=false"));

    // Qt reads its scale only as the application starts.
    synapsys::theme::DisplayPrefs::applyAppScaleBeforeStart();

    // Started for a synapsys: link, from wherever it came: the program and that link, nothing Qt could read as
    // one of its options.
    argc = synapsys::utils::linkOnlyArguments(argc, argv);

    App app(argc, argv);
    synapsys::theme::DisplayPrefs::forgetAppScaleEnvironment();
    return app.run();
}
