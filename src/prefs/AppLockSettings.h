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

#include "src/model/Backoff.h"

#include <QString>

namespace synapsys::utils::appLock {

    /** @brief The idle times offered, in minutes; 0 locks only when the app starts. */
    inline constexpr int kIdleChoices[] = { 0, 1, 5, 15, 60 };

    /** @brief The idle time a lock just turned on starts with. */
    inline constexpr int kDefaultIdleMinutes = 5;

    /** @brief Wrong passwords the lock page takes before it makes the next try wait. */
    inline constexpr int kFreeTries = 3;

    /** @brief The wait between tries past the free ones, in seconds: 5 s, doubling, at most 15 min. */
    inline constexpr model::Backoff kWait{ 5, 15 * 60 };

    /** @brief How long the next try has to wait after some wrong passwords in a row. */
    inline int waitSeconds(int wrongTries) { return static_cast<int>(kWait.after(wrongTries - kFreeTries)); }

    /** @brief Whether the lock is on for an account. @return false for an id that is not shaped like one. */
    bool enabled(const QString& accountId);

    /** @brief After how many idle minutes the app locks. @return One of kIdleChoices; 0 when it only locks at the start. */
    int idleMinutes(const QString& accountId);

    /** @brief Saves the lock's settings for an account. */
    void store(const QString& accountId, bool on, int minutes);

    /** @brief Forgets an account's lock settings. */
    void forget(const QString& accountId);
}
