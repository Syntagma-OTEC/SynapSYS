/**
 * @file MasterKeyHolders.cpp
 * @brief The one list of stores that keep a copy of the DM master key.
 * @author SashexSRB
 */
#include "MasterKeyHolders.h"

#include "src/store/BlockedUsers.h"
#include "src/store/dm/DmHistoryStore.h"
#include "src/store/FavouriteChannels.h"
#include "src/store/FirstContactStore.h"
#include "src/store/GifFavorites.h"
#include "src/store/KeyLogStore.h"
#include "src/store/MemberNotes.h"
#include "src/store/NotifySettings.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/SavedMessages.h"

namespace synapsys::network::masterkeys {

void replace(const QByteArray& oldKey, const QByteArray& newKey) {
    DmHistoryStore::replaceKey(oldKey, newKey);
    GifFavorites::instance().replaceKey(newKey);
    FavouriteChannels::instance().replaceKey(newKey);
    NotifySettings::instance().replaceKey(newKey);
    MemberNotes::instance().replaceKey(newKey);
    SavedMessages::instance().replaceKey(newKey);
    FirstContactStore::instance().replaceKey(newKey);
    KeyLogStore::instance().replaceKey(newKey);
    PlexusPeersStore::instance().replaceKey(newKey);
    BlockedUsers::instance().replaceKey(newKey);
}

}
