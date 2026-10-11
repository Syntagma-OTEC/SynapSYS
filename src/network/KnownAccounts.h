/**
 * @file KnownAccounts.h
 * @brief Which account id each user of a server had when this device first saw it.
 * @author SashexSRB
 *
 * The account id names this device's vault and DM stores for an account, and
 * it is the server's to say. A server that named another id for the same user
 * would have the client start a fresh vault, a new DM identity and an empty
 * list of verified contacts, and any key it then handed out for a peer would
 * be taken as a first contact. So the id is remembered per server and per
 * user, by user id and by name, and a login where the server names another
 * one is refused.
 *
 * The file holds no secret, only ids, and lives in the private data directory
 * like everything else there.
 */

#pragma once

#include <QString>

namespace synapsys::network {

    /**
     * @class KnownAccounts
     * @brief Remembers the account id of each user this device has logged in as.
     */
    class KnownAccounts {
    public:
        /** @brief What a login's account id is, against what was seen before. */
        enum class Verdict {
            New,     ///< Neither the user id nor the name was seen on this server.
            Same,    ///< Seen before, with this account id.
            Changed  ///< Seen before, with another account id.
        };

        /**
         * @brief Compares a login's account id with the one remembered.
         * @param serverTag LocalVault::serverTag() of the server's identity key.
         * @param userId The user id the server sent.
         * @param username The account name the server sent.
         * @param accountId The account id the server sent.
         * @return Changed if either the user id or the name was seen with
         *         another account id, or the account id with another user
         *         id or name.
         */
        static Verdict check(const QString& serverTag, const QString& userId,
                             const QString& username, const QString& accountId);

        /**
         * @brief Whether two account names are one, as the server compares them.
         * @param a One name.
         * @param b The other.
         * @return true if they are the same without regard to case.
         */
        static bool sameName(const QString& a, const QString& b);

        /**
         * @brief Whether an account id is remembered for another user or name.
         *
         * A new account the server names with an id this device keeps a
         * vault for is not new: going on would set that vault aside.
         *
         * @param serverTag LocalVault::serverTag() of the server's identity key.
         * @param userId The new account's user id.
         * @param username The new account's name.
         * @param accountId The account id the server sent.
         * @return true if the id is remembered under another user id or name.
         */
        static bool heldByAnother(const QString& serverTag, const QString& userId,
                                  const QString& username, const QString& accountId);

        /**
         * @brief Remembers a login's account id.
         *
         * Call after check() did not say Changed. The name is remembered
         * afresh each time, so a rename moves it along with the account.
         *
         * @param serverTag LocalVault::serverTag() of the server's identity key.
         * @param userId The user id.
         * @param username The account name.
         * @param accountId The account id.
         */
        static void remember(const QString& serverTag, const QString& userId,
                             const QString& username, const QString& accountId);

        /**
         * @brief Forgets one account of one server: one deleted from this device.
         * @param serverTag LocalVault::serverTag() of the server's identity key.
         * @param accountId The account id.
         */
        static void forgetAccount(const QString& serverTag, const QString& accountId);

        /**
         * @brief Forgets every account of one server: one the user removed or stopped trusting.
         * @param serverTag LocalVault::serverTag() of the server's identity key.
         */
        static void forgetServer(const QString& serverTag);

        /**
         * @brief Where the record is kept.
         * @return known_accounts.json in the data directory.
         */
        static QString path();
    };

}
