/**
 * @file LinkArguments.h
 * @brief A start for a synapsys: link keeps nothing of its command line but the program and that link.
 * @author SashexSRB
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

    /** @brief Cuts a command line holding a synapsys: link down to {argv[0], that link}, in place. */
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
