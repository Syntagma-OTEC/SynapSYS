/**
 * @file DeviceNames.h
 * @brief What the account's other devices are called, and what they run on, as this device knows it (17d).
 * @author SashexSRB
 *
 * A device's own name and platform are in its device file (DeviceIdentity).
 * The others' come with the link transfer (its "devices" item), from the
 * device that links a new one (it knows the new one's platform), and from
 * device-name markers between one's own devices. Never from the server,
 * never to contacts. Kept in dm_device_names_<account>.json, sealed under
 * the master key like every store (LocalVault.h).
 */

#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

namespace synapsys::network {

    /**
     * @class DeviceNames
     * @brief Loads and stores the names of the account's devices, by device id.
     */
    class DeviceNames {
    public:
        /** @brief What is known of one device. */
        struct Entry {
            QString name;      ///< As cleaned by DeviceIdentity::cleanName(); may be empty.
            QString platform;  ///< "linux", "windows", "macos", "other", or empty when not known.
        };

        /** @brief Most entries kept. */
        static constexpr int kMaxEntries = 16;

        /**
         * @brief The names kept.
         * @return Them by device id; empty when none are kept or the file does not open.
         */
        static QMap<QString, Entry> load(const QString& accountId, const QByteArray& masterKey);

        /**
         * @brief Replaces what is kept. Ids that are not device ids are dropped; names are cleaned.
         * @return false when it could not be written.
         */
        static bool store(const QString& accountId, const QByteArray& masterKey, const QMap<QString, Entry>& names);

        /**
         * @brief Sets one device's name, and its platform when given, keeping the rest.
         * @return false when it could not be written.
         */
        static bool set(const QString& accountId, const QByteArray& masterKey, const QString& deviceId,
                        const QString& name, const QString& platform = QString());

        /** @brief Keeps only the devices on @p listed (a device removed takes its name with it). */
        static void keepOnly(const QString& accountId, const QByteArray& masterKey, const QStringList& listed);

        /** @brief Deletes the file. */
        static void remove(const QString& accountId);

    private:
        static QString pathFor(const QString& accountId);
    };
}
