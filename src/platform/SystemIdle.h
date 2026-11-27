/**
 * @file SystemIdle.h
 * @brief How long the computer has gone without keyboard or mouse input, wherever it went.
 * @author SashexSRB
 */

#pragma once

#include <QtGlobal>

namespace synapsys::utils {

    /** @brief Milliseconds since the last keyboard or mouse input anywhere on this computer. */
    qint64 systemIdleMs();

}
