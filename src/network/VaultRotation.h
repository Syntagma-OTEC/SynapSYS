/**
 * @file VaultRotation.h
 * @brief Seals every file again under a new master key, in the background.
 * @author SashexSRB
 *
 * A rotation (LocalVault::beginRotation) makes the new key at once and keeps
 * the old ones in the vault. This is the rest of it: each file of the
 * account is opened under the old key it names and sealed under the new one,
 * oldest written first, one at a time, through a temporary file and a rename.
 * The app goes on as before meanwhile, since every file opens under the key
 * it names. Once a pass over every file finds nothing left under an old key,
 * the old keys leave the vault and memory.
 *
 * Stopped at the end of a session; the next session that opens the vault
 * finds the rotation still recorded there and starts it again, so a crash or
 * a kill at any point only delays it.
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

#include <atomic>

namespace synapsys::network {

    /**
     * @class VaultRotation
     * @brief Runs a rotation's sealing on a thread of its own.
     */
    class VaultRotation {
    public:
        /**
         * @brief Starts sealing the account's files under @p currentKey, ending any run before.
         * @param accountId The account.
         * @param currentKey The vault's current key.
         * @param oldKeys The keys it replaced; nothing is done without any.
         */
        static void start(const QString& accountId, const QByteArray& currentKey, const QList<QByteArray>& oldKeys);

        /** @brief Stops the run, if any, and waits for the file it is on. */
        static void stop();

        /** @return Whether a run is going. */
        static bool running();

        /**
         * @brief The whole of a run, on the calling thread.
         *
         * Passes over every file until one changes nothing, at most a few;
         * then ends the rotation in the vault and wipes the old keys held.
         *
         * @param accountId The account.
         * @param currentKey The vault's current key.
         * @param oldKeys The keys it replaced.
         * @param cancel Set to stop between two files.
         * @return true if the rotation ended.
         */
        static bool resealAll(const QString& accountId, const QByteArray& currentKey,
                              const QList<QByteArray>& oldKeys, const std::atomic<bool>& cancel);
    };

}
