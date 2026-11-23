/**
 * @file SecretWipe.h
 * @brief Overwriting a secret held in a string where it lives.
 * @author SashexSRB
 *
 * QString::fill() copies the buffer first when others share it (a line edit,
 * a label, a signal's argument), so it blanks a private copy and leaves the
 * original as it was until it is freed. Writing through the shared buffer
 * itself reaches every holder, which is what a wipe is for.
 */

#pragma once

#include <QString>

#include <sodium.h>

namespace synapsys::ui {

    /**
     * @brief Overwrites a string that held a secret in place, then empties it.
     *
     * Every string sharing the buffer reads as zeros afterwards, so call it
     * only when none of them is still needed.
     *
     * @param secret The string.
     */
    inline void wipeInPlace(QString& secret) {
        if (!secret.isEmpty())
            sodium_memzero(const_cast<QChar*>(secret.constData()), static_cast<size_t>(secret.size()) * sizeof(QChar));
        secret.clear();
    }

}
