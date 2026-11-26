/**
 * @file MasterKeyHolders.cpp
 * @brief The one list of stores that keep a copy of the DM master key.
 * @author SashexSRB
 */
#include "MasterKeyHolders.h"

#include "src/store/BlockedUsers.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/GifFavorites.h"
#include "src/store/SealedAccountStore.h"

namespace synapsys::network::masterkeys {

void replace(const QByteArray& oldKey, const QByteArray& newKey) {
    DmHistoryStore::replaceKey(oldKey, newKey);
    GifFavorites::instance().replaceKey(newKey);
    SealedStores::replaceKeyAll(newKey);
    BlockedUsers::instance().replaceKey(newKey);
}

}
