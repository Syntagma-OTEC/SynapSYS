/**
 * @file DmUnreadStore.h
 * @brief How many messages each DM conversation has waiting, kept across restarts.
 * @author SashexSRB
 *
 * Sealed under the account's master key like the DM history it counts: who
 * wrote to you and how much is as private as what they wrote.
 */

#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>

namespace synapsys::network {

    /**
     * @class DmUnreadStore
     * @brief Unread count per peer, for one account.
     */
    class DmUnreadStore {
    public:
        /**
         * @brief Reads the saved counts.
         * @param ownAccountId The local account.
         * @param masterKey Its master key.
         * @return Count per peer user id; empty if nothing is saved or it will not open.
         */
        static QHash<QString, int> load(const QString& ownAccountId, const QByteArray& masterKey);

        /**
         * @brief Replaces the saved counts.
         * @param ownAccountId The local account.
         * @param masterKey Its master key.
         * @param counts Count per peer user id; zero entries are dropped.
         */
        static void save(const QString& ownAccountId, const QByteArray& masterKey, const QHash<QString, int>& counts);

    private:
        /**
         * @brief Where an account's counts live.
         * @param ownAccountId The local account.
         * @return The file path.
         */
        static QString pathFor(const QString& ownAccountId);
    };

}
