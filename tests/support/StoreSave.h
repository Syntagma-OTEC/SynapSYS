/**
 * @file StoreSave.h
 * @brief A sealed store's protected save(), for tests: MSVC names member access in its symbols, so no "#define protected public".
 */
#pragma once

#include "src/store/SealedAccountStore.h"

namespace synapsys::test {

/** @brief Saves @p store now, through a derived class's pointer to its save(). */
inline void saveStore(const network::SealedAccountStore& store) {
    struct Reach : network::SealedAccountStore {
        static auto pointer() { return &Reach::save; }
    };
    (store.*Reach::pointer())();
}

}
