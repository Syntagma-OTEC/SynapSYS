/** @file KeyRing.h @brief The master keys a session holds in memory, by id, and which key replaced which. */
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace synapsys::network {

    /** @brief The master keys at hand, so a file opens under whichever key it names. */
    class KeyRing {
    public:
        /** @brief A rotation keeps the keys it replaced until every file is sealed again; past this many, a new one waits. */
        static constexpr int kMaxOldKeys = 16;

        /** @return A key's id as envelopes name it: 16 hex characters of a hash under its own domain, saying nothing of the key; empty for a wrong size. */
        static QString keyId(const QByteArray& key);

        /** @brief Holds @p currentKey and the @p oldKeys it replaced; sealing under an old one seals under @p currentKey, for as long as the process runs, so a worker's stale copy never writes under it. */
        static void holdKeys(const QByteArray& currentKey, const QList<QByteArray>& oldKeys);

        /** @brief Wipes the old keys held for @p currentKey; sealing under them still goes to it. */
        static void releaseOldKeys(const QByteArray& currentKey);

        /** @brief Wipes every key held; for the end of a session. */
        static void forgetKeys();

        /** @brief Wipes these keys if held, and what they redirect to; for an opening whose result was dropped. */
        static void dropKeys(const QList<QByteArray>& keys);

        /** @return Whether @p newKey is @p key, or the key that replaced it through the rotations held. */
        static bool isSucceededBy(const QByteArray& key, const QByteArray& newKey);

        /** @return The key to seal under in place of @p key: the key that replaced it, or itself. */
        static QByteArray sealingKey(const QByteArray& key);

    private:
        friend class SealedFiles;

        /** @return A held key by id, copied; empty when none is held under it. */
        static QByteArray heldKey(const QString& kid);

        /** @return Every held key, copied. */
        static QList<QByteArray> heldKeys();
    };

}
