/**
 * @file DeviceIdentity.h
 * @brief This device's id, name and platform for one account (linked devices, 17d).
 * @author SashexSRB
 *
 * Every device an account runs on has a key of its own (Ed25519), made once,
 * the first time the account opens its vault here, and an id that is the
 * hash of that key: 16 bytes as 32 lower-case hex digits (deviceIdFor()).
 * The server binds a connection to the id only when the device signs the
 * connection's nonce with the key (DEVICE_HELLO, deviceHelloMessage()), so
 * knowing an id, or the account's password, is not being that device. The
 * signed device list names ids, and DM sessions are kept per device of a peer.
 *
 * The name and platform never reach the server or any contact: they travel
 * only to the account's own devices, inside the link transfer and sealed
 * controls.
 *
 * Kept in dm_device_<account>.json, sealed under the master key like every
 * store (LocalVault.h). Never exported to another device: each one has its own.
 * A file from before device keys (a random id and no key) opens, but is no
 * device any more: loadOrCreate() makes a new identity in its place.
 */

#pragma once

#include <QByteArray>
#include <QString>

namespace synapsys::network {

    /**
     * @class DeviceIdentity
     * @brief Loads, creates and renames the device file of an account.
     */
    class DeviceIdentity {
    public:
        /** @brief Longest device name, in characters. */
        static constexpr int kMaxNameLength = 64;

        /**
         * @struct Device
         * @brief What the device file holds.
         */
        struct Device {
            QString deviceId;        ///< 32 lower-case hex digits, deviceIdFor(signPublicKey).
            QString name;            ///< What the user calls this device; may be empty.
            QString platform;        ///< "linux", "windows", "macos" or "other".
            QByteArray signPublicKey; ///< The device's own Ed25519 public key, 32 bytes.
            QByteArray signSecretKey; ///< Its secret half, 64 bytes; never leaves this device.

            /** @return Whether it holds a key pair and the id that key names. */
            bool isValid() const;

            /** @brief Overwrites the secret key, then empties it. */
            void wipeSecret();

            /**
             * @brief Signs the connection's nonce: what DEVICE_HELLO carries.
             * @param serverIdentityKey The server's Ed25519 identity key.
             * @param userId The account, as its decimal id.
             * @param nonce The connection's device nonce, 32 bytes.
             * @return The 64-byte signature over deviceHelloMessage(), or empty when invalid.
             */
            QByteArray signHello(const QByteArray& serverIdentityKey, const QString& userId,
                                 const QByteArray& nonce) const;
        };

        /**
         * @brief The device file of the account, made now if there is none.
         *
         * A new file gets a fresh key pair and the id it names, the platform
         * this build runs on, and the host's name as its name (trimmed to
         * kMaxNameLength). A file from before device keys is replaced the
         * same way, keeping its name.
         *
         * @param accountId The local account.
         * @param masterKey The account's master key.
         * @param renewed Set to whether a file from before device keys was replaced just now.
         * @return The device; invalid when the file exists but does not open
         *         (another key, damaged) or cannot be written. A file that does
         *         not open is never replaced here: the caller decides.
         */
        static Device loadOrCreate(const QString& accountId, const QByteArray& masterKey, bool* renewed = nullptr);

        /**
         * @brief The device file of the account, without making one.
         * @return The device, or an invalid one when there is no usable file.
         */
        static Device load(const QString& accountId, const QByteArray& masterKey);

        /** @return Whether the account has a device file here. */
        static bool exists(const QString& accountId);

        /**
         * @brief Renames this device.
         * @param name The new name; trimmed, control characters dropped, at most kMaxNameLength.
         * @return false when there is no usable device file or it could not be written.
         */
        static bool setName(const QString& accountId, const QByteArray& masterKey, const QString& name);

        /**
         * @brief Deletes the device file (Start over, or a removed device erasing its material).
         */
        static void remove(const QString& accountId);

        /**
         * @brief The platform this build runs on, from QSysInfo.
         * @return "linux", "windows", "macos" or "other".
         */
        static QString currentPlatform();

        /**
         * @brief A device name as it is kept: trimmed, without control characters, at most kMaxNameLength.
         * @param name As typed or received.
         */
        static QString cleanName(const QString& name);

        /** @return Whether @p platform is one of the four platform strings. */
        static bool isPlatform(const QString& platform);

        /**
         * @brief The id a device key names.
         *
         * BLAKE2b with a 16-byte output and no key over the ASCII tag
         * "SynapSYS/dm/device-id/v1" followed by the 32-byte public key, as
         * 32 lower-case hex digits. The server checks the same.
         *
         * @param signPublicKey The device's Ed25519 public key.
         * @return The id, or empty for a key of the wrong size.
         */
        static QString deviceIdFor(const QByteArray& signPublicKey);

        /** @return 16 fresh random bytes as 32 lower-case hex digits (a link's session id). */
        static QString randomHexId();

    private:
        /** @brief What reading the device file found. */
        enum class FileState { Missing, Unreadable, BeforeKeys, Usable };

        static FileState read(const QString& accountId, const QByteArray& masterKey, Device& out);
        static QString pathFor(const QString& accountId);
        static bool store(const QString& accountId, const QByteArray& masterKey, const Device& device);
    };

}
