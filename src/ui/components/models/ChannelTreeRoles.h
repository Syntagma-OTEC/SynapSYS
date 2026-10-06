/**
 * @file ChannelTreeRoles.h
 * @brief The data roles the channel tree's items carry.
 * @author SashexSRB
 */

#pragma once

#include <Qt>

/** @brief Role for storing persistent IDs in QStandardItem. */
const int PersistentIdRole = Qt::UserRole + 10;

/** @brief A channel's kind, as the int of a synapsys::model::ChannelType; categories have none. */
const int ChannelTypeRole = Qt::UserRole + 11;
