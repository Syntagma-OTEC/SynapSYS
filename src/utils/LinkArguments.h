/**
 * @file LinkArguments.h
 * @brief A start for a synapsys: link keeps nothing of its command line but the program and that link (17b).
 * @author SashexSRB
 *
 * The OS starts the app with a link it got from anywhere (a web page, a
 * message). Qt reads options from the command line before the app does
 * (-platform, -plugin, -style, -qmljsdebugger ...), so a crafted link handed
 * on beside other arguments could make Qt load something. A command line with
 * a link is cut down to the program and the first link before Qt sees it.
 *
 * Plain C++, no Qt: it runs before QApplication exists.
 */

#pragma once

#include <cctype>
#include <cstring>

namespace synapsys::utils {

    /** @return Whether @p arg starts with "synapsys:", in any case. */
    inline bool isLinkArgument(const char* arg) {
        static constexpr char kScheme[] = "synapsys:";
        if (!arg) return false;
        for (std::size_t i = 0; i < sizeof(kScheme) - 1; ++i) {
            if (arg[i] == '\0') return false;
            if (std::tolower(static_cast<unsigned char>(arg[i])) != kScheme[i]) return false;
        }
        return true;
    }

    /**
     * @brief Cuts a command line holding a synapsys: link down to {argv[0], that link}, in place.
     * @param argc The argument count.
     * @param argv The arguments; argv[argc] is null and stays so.
     * @return The new count: 2 when a link was among the arguments, else @p argc unchanged.
     */
    inline int linkOnlyArguments(int argc, char** argv) {
        if (argc < 2 || !argv) return argc;
        for (int i = 1; i < argc; ++i) {
            if (!isLinkArgument(argv[i])) continue;
            argv[1] = argv[i];
            argv[2] = nullptr;
            return 2;
        }
        return argc;
    }

}
