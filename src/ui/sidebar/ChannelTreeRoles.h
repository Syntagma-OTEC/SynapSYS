/**
 * @file ChannelTreeRoles.h
 * @brief The data roles the channel tree's items carry.
 * @author SashexSRB
 */

#pragma once

#include <QModelIndex>
#include <Qt>

/** @brief Role for storing persistent IDs in QStandardItem. */
const int PersistentIdRole = Qt::UserRole + 10;

/** @brief A channel's kind, as the int of a synapsys::model::ChannelType; categories have none. */
const int ChannelTypeRole = Qt::UserRole + 11;

/** @brief Whether a channel has a slow mode, as the tree said. */
const int ChannelSlowModeRole = Qt::UserRole + 12;

/** @brief Whether a channel is locked now, as the tree said. */
const int ChannelLockedRole = Qt::UserRole + 13;

/** @brief Set on the favourites section's own row, above the channel list; see FavouritesController. */
const int FavouritesSectionRole = Qt::UserRole + 14;

/** @brief A Plexus Hub's row and its channels' rows (the Hubs tab): the hub's key. */
const int HubKeyRole = Qt::UserRole + 30;

/** @brief A category's badge at its right end: the server's shown name (a hub's host); empty for none. */
const int CategoryBadgeRole = Qt::UserRole + 31;

/** @brief That server's key, for its badge. */
const int CategoryBadgeKeyRole = Qt::UserRole + 32;

/** @brief That server's icon, for its badge. */
const int CategoryBadgeIconRole = Qt::UserRole + 33;

/** @brief What the badge's tooltip says, over the badge only. */
const int CategoryBadgeTipRole = Qt::UserRole + 34;

/** @brief A line under a category's name, in the warning color (a hub's host offline); empty for none. */
const int CategoryNoteRole = Qt::UserRole + 35;

/**
 * @brief Whether a row of the channel tree is a thread.
 *
 * Categories hold channels, and channels the threads shown under them: a
 * thread is the only row two levels down. What walks categories and their
 * channels never meets one.
 */
inline bool isThreadRow(const QModelIndex& index) {
    return index.isValid() && index.parent().isValid() && index.parent().parent().isValid();
}
