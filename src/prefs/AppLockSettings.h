/**
 * @file AppLockSettings.h
 * @brief Whether the app lock is on for an account on this device, and after how long idle it locks.
 * @author SashexSRB
 *
 * Kept per account in the settings file, as the device's own choice: the
 * server never hears of it. With the lock on, a remembered sign-in keeps no
 * key that opens the vault without the password (see LocalVault's device wrap).
 */

#pragma once

#include <QString>

namespace synapsys::utils::appLock {

    /** @brief The idle times offered, in minutes; 0 locks only when the app starts. */
    inline constexpr int kIdleChoices[] = { 0, 1, 5, 15, 60 };

    /** @brief The idle time a lock just turned on starts with. */
    inline constexpr int kDefaultIdleMinutes = 5;

    /** @brief Wrong passwords the lock page takes before it makes the next try wait. */
    inline constexpr int kFreeTries = 3;

    /** @brief The longest wait between two tries, in seconds. */
    inline constexpr int kMaxWaitSeconds = 15 * 60;

    /**
     * @brief How long the next try has to wait after some wrong passwords in a row.
     * @param wrongTries Wrong passwords since the last right one.
     * @return 0 up to kFreeTries, then 5 seconds, doubling with each wrong one, at most kMaxWaitSeconds.
     */
    inline int waitSeconds(int wrongTries) {
        if (wrongTries <= kFreeTries) return 0;

        // Past the point where doubling reaches the ceiling, so the shift stays small.
        const int doublings = wrongTries - kFreeTries - 1;
        if (doublings >= 10) return kMaxWaitSeconds;
        const int seconds = 5 << doublings;
        return seconds > kMaxWaitSeconds ? kMaxWaitSeconds : seconds;
    }

    /**
     * @brief Whether the lock is on for an account.
     * @param accountId The account.
     * @return false for an id that is not shaped like one.
     */
    bool enabled(const QString& accountId);

    /**
     * @brief After how many idle minutes the app locks.
     * @param accountId The account.
     * @return One of kIdleChoices; 0 when it only locks at the start.
     */
    int idleMinutes(const QString& accountId);

    /**
     * @brief Saves the lock's settings for an account.
     * @param accountId The account; nothing is saved for an id not shaped like one.
     * @param on Whether the lock is on.
     * @param minutes The idle time; anything not in kIdleChoices is kDefaultIdleMinutes.
     */
    void store(const QString& accountId, bool on, int minutes);

    /**
     * @brief Forgets an account's lock settings.
     * @param accountId The account.
     */
    void forget(const QString& accountId);
}
