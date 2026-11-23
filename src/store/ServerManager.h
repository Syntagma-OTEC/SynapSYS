/**
 * @file ServerManager.h
 * @brief Manages the client's list of saved server connections.
 * @author SashexSRB
 */

#pragma once

#include "src/model/SavedServer.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace synapsys::network {

    /**
     * @class ServerManager
     * @brief Reads, edits and persists the saved-server list.
     */
    class ServerManager {
    public:
        /**
         * @brief Loads the saved list.
         * @param filePath Overridable for tests; defaults to saved_servers.json in AppData.
         */
        explicit ServerManager(const QString& filePath = defaultPath());

        /**
         * @brief Every saved server, in the order they were added.
         * @return A copy of the list.
         */
        QVector<model::SavedServer> servers() const { return servers_; }

        /**
         * @brief Adds an entry under a freshly generated id.
         * @param name Display name for the entry.
         * @param host Hostname or address.
         * @param port Port to connect to, 0 for automatic.
         * @return The entry as stored, including its new id.
         */
        model::SavedServer add(const QString& name, const QString& host, quint16 port);

        /**
         * @brief Adds an entry under an id the caller already generated.
         *
         * Used when the id had to exist before the server's name was known.
         *
         * @param id The identifier to store under.
         * @param name Display name for the entry.
         * @param host Hostname or address.
         * @param port Port to connect to, 0 for automatic.
         * @return The entry as stored.
         */
        model::SavedServer addWithId(const QString& id, const QString& name, const QString& host, quint16 port);

        /**
         * @brief Deletes the entry with this id, if there is one.
         * @param id The entry's identifier.
         */
        void remove(const QString& id);

        /**
         * @brief Puts the entries in the order of @p ids, as dragged; Ctrl+1 is the first.
         *
         * An id not saved is passed over, and a saved one not named keeps its
         * place after the named ones.
         *
         * @return Whether the order changed, and was saved.
         */
        bool setOrder(const QStringList& ids);

        /**
         * @brief Looks an entry up by id.
         * @param id The entry's identifier.
         * @param out Receives the entry when it is found.
         * @return true if @p id was found, in which case @p out is filled.
         */
        bool find(const QString& id, model::SavedServer& out) const;

        /**
         * @brief Stores the icon a server announced.
         *
         * Not rewritten when it is the one already kept, and not kept when it
         * is larger than kMaxIconBase64: every handshake announces it, and
         * the whole file is written each time it changes.
         *
         * @param id The entry's identifier.
         * @param iconBase64 The icon as base64.
         * @return Whether what is kept changed.
         */
        bool setIcon(const QString& id, const QString& iconBase64);

        /**
         * @brief Updates the name of a saved server, as it signed it in a handshake.
         * @param id The entry's identifier.
         * @param name The name, already cleaned for showing.
         * @return Whether what is kept changed.
         */
        bool setName(const QString& id, const QString& name);

        /** @brief Longest icon kept, as base64 (a little over 512 KB of picture). */
        static constexpr qsizetype kMaxIconBase64 = 700 * 1024;

        /**
         * @brief Stores whether a server said its Apoptosis Codes are armed.
         * @param id The entry's identifier.
         * @param armed What its last handshake said.
         * @return true if that changed what was stored.
         */
        bool setApoptosisArmed(const QString& id, bool armed);

    private:
        /** @brief File the list is read from and written to. */
        QString path;

        /** @brief The saved entries, in list order. */
        QVector<model::SavedServer> servers_;

        /**
         * @brief The list's location when the caller does not name one.
         * @return Path to saved_servers.json in the local app data directory.
         */
        static QString defaultPath();

        /** @brief Reads the file into @ref servers_, leaving it empty if absent. */
        void load();

        /** @brief Writes @ref servers_ back to the file. */
        void save() const;
    };

}
