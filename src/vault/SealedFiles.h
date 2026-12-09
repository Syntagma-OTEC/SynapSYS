/** @file SealedFiles.h @brief The sealed envelope every local store shares, and how their files are read and written. */
#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>
#include <stdexcept>

class QRecursiveMutex;

namespace synapsys::network {

    /** @brief Seals and opens the envelopes the stores keep, and writes their files whole or not at all. */
    class SealedFiles {
    public:
        static constexpr int kSealedFormat = 1; ///< The newest "format" beside a seal this client reads (absent is 1); a later one is refused, left as it is.

        struct NewerFormat : std::runtime_error {
            NewerFormat() : std::runtime_error("LOCAL_DATA_NEWER") {}
        };

        /** @return @p plaintext sealed: `nonce`, `cipher` and the key's id ("kid"); a key a rotation replaced seals under its successor (KeyRing). */
        static QJsonObject seal(const QByteArray& key, const QByteArray& plaintext);

        /** @return What @p envelope holds, opened under the key it names when held, else @p key or any key held; throws when none opens it, NewerFormat for a later format. */
        static QByteArray open(const QByteArray& key, const QJsonObject& envelope);

        /** @return The file with every envelope opened under @p key (or one the ring holds) as {"$plain": base64}, for another device; secrets in the clear, wipe it when done. Nothing if absent, unparseable, or one does not open. */
        static std::optional<QJsonObject> openedCopy(const QString& path, const QByteArray& key);

        /** @return The reverse of openedCopy(): every {"$plain": ...} sealed under @p key; nothing when one is not base64. */
        static std::optional<QJsonObject> sealedCopy(const QJsonObject& opened, const QByteArray& key);

        /** @brief Writes @p obj through a temporary file renamed into place, under fileLock(): a half-written seal is a lost conversation. */
        static void writeJsonAtomically(const QString& path, const QJsonObject& obj);

        /** @return The JSON object in @p path; empty when absent or unparseable. */
        static QJsonObject readJson(const QString& path);

        /** @return The JSON a file sealed under @p key holds; empty for no file; throws when it holds no seal, does not open or is not JSON. */
        static QJsonDocument readSealed(const QString& path, const QByteArray& key);

        /** @brief Seals @p json under @p key, wipes the plaintext and writes it atomically; throws when it cannot. */
        static void writeSealed(const QString& path, const QByteArray& key, const QJsonDocument& json);

        /** @return The lock @p path is written under: one of a fixed set, recursive, so a read, change and write can hold it across all three; taken after the vault lock, before the key ring's. */
        static QRecursiveMutex& fileLock(const QString& path);

        /** @brief Removes a file under its fileLock(), so a reseal never writes it back. @return Whether it was removed. */
        static bool removeFile(const QString& path);

        /** @brief What resealFile() did to one file. */
        struct Resealed {
            int resealed = 0;   ///< Envelopes sealed again under the current key.
            int unreadable = 0; ///< Envelopes naming an old key that did not open under it.
        };

        /** @brief Seals again under @p currentKey every envelope one of @p oldKeys opens, read and written under fileLock(), the file left as it is when nothing changed; throws when it cannot write. */
        static Resealed resealFile(const QString& path, const QByteArray& currentKey, const QList<QByteArray>& oldKeys);

    private:
        friend class LocalVault;

        /** @return open() under exactly @p key, whatever the envelope names; throws when it does not open. */
        static QByteArray openRaw(const QByteArray& key, const QJsonObject& envelope);

        /** @return seal() without a key id: for wraps, whose key is derived. */
        static QJsonObject sealRaw(const QByteArray& key, const QByteArray& plaintext);
    };

}
