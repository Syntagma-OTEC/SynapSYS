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
