#pragma once

#include <QByteArray>

#include <sodium.h>

namespace synapsys::voice {

    /**
     * @brief A call key's bytes in a buffer of their own.
     *
     * A QByteArray copy shares its buffer, and wiping a shared one only wipes
     * a detached copy: each holder of a call key keeps its own, and wipes it
     * with wipeKey().
     */
    inline QByteArray ownedKey(const QByteArray& key) {
        return key.isEmpty() ? QByteArray() : QByteArray(key.constData(), key.size());
    }

    /** @brief Zeroes @p key's own buffer in place and empties it. */
    inline void wipeKey(QByteArray& key) {
        if (!key.isEmpty()) sodium_memzero(const_cast<char*>(key.constData()), size_t(key.size()));
        key.clear();
    }

}
