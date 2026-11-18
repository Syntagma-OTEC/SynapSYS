/**
 * @file MasterKeyHolders.cpp
 * @brief The one list of stores that keep a copy of the DM master key.
 * @author SashexSRB
 */
#include "MasterKeyHolders.h"

#include "BlockedUsers.h"
#include "DmHistoryStore.h"
#include "FavouriteChannels.h"
#include "FirstContactStore.h"
#include "GifFavorites.h"
#include "KeyLogStore.h"
#include "MemberNotes.h"
#include "NotifySettings.h"
#include "PlexusPeersStore.h"
#include "SavedMessages.h"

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
