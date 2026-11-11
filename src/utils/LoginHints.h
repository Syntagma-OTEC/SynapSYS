/**
 * @file LoginHints.h
 * @brief What a device remembers about logging in to one account on one server.
 *
 * Two things, neither of them a secret that logs anyone in:
 * - the known-device cookie the server handed out at the last password login,
 *   which lets this device's next one skip the budgets strangers share;
 * - whether the account was last seen to keep nothing from before protocol 53,
 *   so the old credential need not be derived and sent beside the new one.
 *
 * Kept in the app's settings under a keyed name made of the server's identity
 * key and the account's name, so the file lists neither.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::auth {

    /**
     * @struct LoginHints
     * @brief One account's hints; empty ones for an account never logged in to here.
     */
    struct LoginHints {
        QString device;      ///< The known-device cookie; empty for none.
        bool modern = false; ///< The account kept nothing from before protocol 53 when last seen.

        /** @brief The hints for @p username on the server with @p serverIdentityKey. */
        static LoginHints load(const QByteArray& serverIdentityKey, const QString& username);

        /** @brief Keeps these for @p username on that server. */
        void save(const QByteArray& serverIdentityKey, const QString& username) const;

        /** @brief Forgets the hints for @p username on that server: an Apoptosis erase leaves no trace of the account here. */
        static void forget(const QByteArray& serverIdentityKey, const QString& username);
    };

} // namespace synapsys::auth
