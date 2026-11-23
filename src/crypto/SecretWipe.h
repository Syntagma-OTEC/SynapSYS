/**
 * @file SecretWipe.h
 * @brief Overwriting secrets held in Qt buffers: the owned wipe and the shared wipe.
 *
 * Qt buffers are shared on copy. wipeOwned zeroes this holder's copy only (detaching it first when shared), so the
 * other holders keep theirs. wipeShared zeroes the buffer where it lives, so every holder reads zeros: use it only when
 * none of them is still needed (QString::fill() would blank a private copy and leave the original).
 */

#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <sodium.h>

namespace synapsys::crypto {

    /** @brief Zeroes this holder's own copy (detached first when shared), then empties it. */
    inline void wipeOwned(QByteArray& bytes) {
        if (!bytes.isEmpty()) sodium_memzero(bytes.data(), static_cast<size_t>(bytes.size()));
        bytes.clear();
    }

    /** @brief Zeroes this holder's own copy of a text (detached first when shared), then empties it. */
    inline void wipeOwned(QString& text) {
        if (!text.isEmpty()) sodium_memzero(text.data(), static_cast<size_t>(text.size()) * sizeof(QChar));
        text.clear();
    }

    /** @brief wipeOwned on every key of a list, then empties the list. */
    inline void wipeOwned(QList<QByteArray>& keys) {
        for (QByteArray& key : keys) wipeOwned(key);
        keys.clear();
    }

    /** @brief wipeOwned on every word of a list, then empties the list. */
    inline void wipeOwned(QStringList& words) {
        for (QString& word : words) wipeOwned(word);
        words.clear();
    }

    /** @brief Zeroes the buffer where it lives, without emptying it: every holder sharing it reads zeros. */
    inline void zeroShared(const QByteArray& bytes) {
        if (!bytes.isEmpty()) sodium_memzero(const_cast<char*>(bytes.constData()), static_cast<size_t>(bytes.size()));
    }

    /** @brief Zeroes the buffer where it lives, then empties this holder: every holder sharing it reads zeros. */
    inline void wipeShared(QByteArray& bytes) {
        zeroShared(bytes);
        bytes.clear();
    }

    /** @brief Zeroes a text's buffer where it lives, then empties this holder: every holder sharing it reads zeros. */
    inline void wipeShared(QString& text) {
        if (!text.isEmpty())
            sodium_memzero(const_cast<QChar*>(text.constData()), static_cast<size_t>(text.size()) * sizeof(QChar));
        text.clear();
    }

    /** @brief The bytes in a buffer of their own, so a later wipe of the copy never reaches the original's holders. */
    inline QByteArray ownedCopy(const QByteArray& bytes) {
        return bytes.isEmpty() ? QByteArray() : QByteArray(bytes.constData(), bytes.size());
    }
}
