/**
 * @file AccountKeys.h
 * @brief The account's sync key and code key, shared by its devices (linked devices, 17d).
 * @author SashexSRB
 *
 * SK (sync key) and CK (code key) are 32 random bytes each, made by the
 * account's first device, handed to every device that links, and replaced
 * when a device is removed, so the removed one holds only the old pair. A
 * pair's version is the version of the device list that brought it in (1
 * for the first device's). Two different pairs of one version settle on the
 * one whose BLAKE2b-256 over sk || ck is lower, on every device alike. The
 * device that made a pair sends it to the others until each acknowledges it
 * (unacked, kept with the pair, never sent). 17d-1 keeps and moves them; the sync log (17d-2) and server-held
 * code wraps (17d-3) are what use them.
 *
 * Kept in dm_account_keys_<account>.json, sealed under the master key like
 * every store (LocalVault.h).
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QtGlobal>

#include <optional>

namespace synapsys::network {

    /**
     * @class AccountKeys
     * @brief Creates, loads, replaces and imports the account keys.
     */
    class AccountKeys {
    public:
        /** @brief Size of each key, in bytes. */
        static constexpr int kKeyBytes = 32;

        /**
         * @struct Keys
         * @brief One generation of the pair. Wipe with wipe() when done.
         */
        struct Keys {
            QByteArray sk;        ///< Sync key, 32 bytes.
            QByteArray ck;        ///< Code key, 32 bytes.
            quint32 version = 0;  ///< The device list version that brought the pair in, from 1.
            QStringList unacked;  ///< Devices still to acknowledge this pair; kept here only, never sent.

            /** @return Whether both keys have the right size and the version is set. */
            bool isValid() const;

            /** @brief Zeroes both keys. */
            void wipe();
        };

        /** @return Whether the account has a key file here. */
        static bool exists(const QString& accountId);

        /**
         * @brief Makes the first pair (version 1) and stores it, unless one is stored already.
         * @return The stored pair (the existing one when there is one), invalid on failure.
         */
        static Keys create(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief The stored pair.
         * @return It, or an invalid one when absent, damaged or under another key.
         */
        static Keys load(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief Replaces the pair with a new random one.
         *
         * For a device removal: the new pair then goes to the remaining
         * devices (toJson(), sealed in a self-session control), until each
         * acknowledges it (acknowledge()).
         *
         * @param listVersion The version of the list without the removed device; the pair's version
         *        (one above the old pair's if that is not higher).
         * @param unacked The devices it goes to.
         * @return The new pair, invalid when there was none to replace or it could not be written.
         */
        static Keys replace(const QString& accountId, const QByteArray& masterKey, quint32 listVersion,
                            const QStringList& unacked = {});

        /**
         * @brief A device says it holds the pair of @p version: it is sent to it no more.
         * @return Whether anything changed.
         */
        static bool acknowledge(const QString& accountId, const QByteArray& masterKey, const QString& deviceId,
                                quint32 version);

        /**
         * @brief Replaces the list of devices still to acknowledge the stored pair.
         * @return false when there is no pair or it could not be written.
         */
        static bool setUnacked(const QString& accountId, const QByteArray& masterKey, const QStringList& unacked);

        /**
         * @brief Of two different pairs of one version, whether @p a is the one every device keeps.
         * @return true when BLAKE2b-256(a.sk || a.ck) is lower than that of @p b.
         */
        static bool preferred(const Keys& a, const Keys& b);

        /**
         * @brief Stores a pair received from another of the account's devices.
         *
         * Never goes back: a pair whose version is lower than the stored one
         * is refused. Another pair of the same version is taken only when it
         * is the preferred() one; otherwise the stored one stays.
         *
         * @return true when the device now holds a pair of that version (taken or kept);
         *         false when the pair is invalid, older, or could not be written.
         */
        static bool import(const QString& accountId, const QByteArray& masterKey, const Keys& keys);

        /**
         * @brief The pair as it travels and is stored: {sk, ck (base64), version}.
         * @note Holds the keys in the clear.
         */
        static QJsonObject toJson(const Keys& keys);

        /**
         * @brief Reads a pair strictly: both keys base64 of 32 bytes, version a positive integer.
         * @return It, or nothing when anything is off.
         */
        static std::optional<Keys> fromJson(const QJsonObject& obj);

        /** @brief Deletes the key file. */
        static void remove(const QString& accountId);

    private:
        static QString pathFor(const QString& accountId);
        static bool store(const QString& accountId, const QByteArray& masterKey, const Keys& keys);
        static Keys fresh(quint32 version);
    };

}
