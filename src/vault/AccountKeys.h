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
 * Keyring (17d-2): every SK the device ever held stays, so sync log entries
 * sealed under an older one (their skv) still open. The file holds the current
 * pair at the top level, as 17d-1 wrote it, and the older SKs under "ring":
 *
 *   {sk, ck, version, unacked?, ring?: [{sk, version}, ...]}   newest first
 *
 * A 17d-1 file (no ring) reads unchanged. replace() moves the current SK into
 * the ring; import() keeps the held ring and adds the SK it replaces, and of
 * two pairs of one version the one not kept goes in too (an entry sealed
 * under it still opens: sksFor()). The link transfer sends the file as it is
 * (LinkTransfer "accountKeys" item), so a new device gets the whole keyring.
 * Only SKs are kept from older pairs; their code keys go.
 *
 * Kept in dm_account_keys_<account>.json, sealed under the master key like
 * every store (LocalVault.h).
 */

#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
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

        /** @brief Most older SKs kept (one per device removal; far more than an account sees). */
        static constexpr int kMaxRing = 256;

        /**
         * @struct OldSk
         * @brief An SK the account held before, by the version it had.
         */
        struct OldSk {
            QByteArray sk;        ///< 32 bytes.
            quint32 version = 0;  ///< From 1.
        };

        /**
         * @struct Keys
         * @brief One generation of the pair. Wipe with wipe() when done.
         */
        struct Keys {
            QByteArray sk;        ///< Sync key, 32 bytes.
            QByteArray ck;        ///< Code key, 32 bytes.
            quint32 version = 0;  ///< The device list version that brought the pair in, from 1.
            QStringList unacked;  ///< Devices still to acknowledge this pair; kept here only, never sent.
            QList<OldSk> ring;    ///< Older SKs, newest first; never the current one.

            /** @return Whether both keys have the right size and the version is set. */
            bool isValid() const;

            /**
             * @brief The SK of @p skv: the current one, or the first of the ring with that version.
             * @return 32 bytes, or empty when none is held.
             */
            QByteArray skFor(quint32 skv) const;

            /** @return Every SK held for @p skv, the one skFor() gives first (two after a settled fork). */
            QList<QByteArray> sksFor(quint32 skv) const;

            /** @brief Zeroes both keys and the ring. */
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
         * @brief Replaces the pair with a new random one; the old SK stays in the ring.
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
         * @brief The pair replace() would make, without storing it (17d-3: the codes wrap it before it is kept).
         *
         * A device removal makes the new backup codes first, and they carry
         * wraps of the new code key: the pair is made here, wrapped, and
         * stored with install() once the server took the codes.
         *
         * @param held The pair held now (its ring and SK go into the new one's ring).
         * @param listVersion As replace() takes it.
         * @return The new pair (wipe it), invalid when @p held is.
         */
        static Keys successor(const Keys& held, quint32 listVersion);

        /**
         * @brief Stores a pair made here by successor() in place of the one held.
         *
         * The held SKs stay in the ring, as replace() keeps them.
         *
         * @return false when @p keys is invalid or not newer than the held pair, or could not be written.
         */
        static bool install(const QString& accountId, const QByteArray& masterKey, const Keys& keys);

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
         * is refused (its SK still joins the ring when missing there).
         * Another pair of the same version is taken only when it is the
         * preferred() one; otherwise the stored one stays. Either way the SK
         * not kept joins the ring, as does the one a newer pair replaces, and
         * a ring that comes with @p keys (fromJson() of toJson(keys, true)).
         *
         * @param ringGrew Set to whether the device holds an SK it did not hold before (a new pair, or
         *        the ring of an older one): entries that did not open may now (17d-3). May be nullptr.
         * @return true when the device now holds a pair of that version (taken or kept);
         *         false when the pair is invalid, older, or could not be written.
         */
        static bool import(const QString& accountId, const QByteArray& masterKey, const Keys& keys,
                           bool* ringGrew = nullptr);

        /**
         * @brief The pair as it travels and is stored: {sk, ck (base64), version}.
         * @param withRing Adds "ring": [{sk, version}] when the ring is not empty (the file has it).
         * @note Holds the keys in the clear.
         */
        static QJsonObject toJson(const Keys& keys, bool withRing = false);

        /**
         * @brief Reads a pair strictly: both keys base64 of 32 bytes, version a positive integer.
         *
         * A "ring" is read too: entries that are malformed, of the current
         * SK or repeated are left out, at most kMaxRing.
         *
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
