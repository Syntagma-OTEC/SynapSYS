/**
 * @file ConfigController.h
 * @brief Handles creation, reading, and modification of the client connection configuration.
 * @author SashexSRB
 *
 * This class manages the application's connection configuration file (`connection.conf`).
 * The configuration file stores the server IP address and port used for connecting
 * to the chat server.
 *
 * If the file does not exist, it is automatically created with default values.
 * The class also provides a GUI dialog allowing the user to edit these settings.
 */

#pragma once

#include <QDir>
#include <QMessageBox>
#include <QHostAddress>

namespace nerv::controller {
    /**
     * @class ConfigController
     * @brief Provides utilities for managing server connection configuration.
     *
     * ConfigController ensures that the application has a valid connection configuration
     * file and provides functions to read and modify the stored server IP and port.
     */
    class ConfigController {
    public:
        /**
         * @brief Constructs a ConfigController object.
         */
        ConfigController();

        /**
         * @brief Creates the configuration file if it does not already exist.
         *
         * The file `connection.conf` will be created in the application's current
         * working directory with default IP and port values.
         *
         * @param parent Optional parent widget used for displaying error dialogs.
         */
        void initializeConfigFile(QWidget* parent = nullptr);

        /**
         * @brief Reads the server connection configuration from the file.
         *
         * The configuration file must contain an IP address and port separated
         * by a space:
         *
         * @code
         * 127.0.0.1 1644
         * @endcode
         *
         * If the file cannot be read or contains invalid data, default values
         * will be returned instead.
         *
         * @param parent Optional parent widget used for displaying error dialogs.
         * @return A pair containing the server IP address and port.
         */
        std::pair<QString, quint16> readConnection(QWidget* parent = nullptr);

        /**
         * @brief Opens a dialog allowing the user to edit the server connection settings.
         *
         * The dialog allows the user to modify the server IP address and port.
         * If valid values are entered, they are written to `connection.conf`.
         *
         * @param parent Parent widget used for the dialog.
         */
        void editConnection(QWidget* parent = nullptr);

    private:
        /** @brief Default server IP used if the configuration file is invalid or missing. */
        static constexpr const char* DEFAULT_IP = "127.0.0.1";

        /** @brief Default server port used if the configuration file is invalid or missing. */
        static constexpr quint16 DEFAULT_PORT = 1644;
    };

}
