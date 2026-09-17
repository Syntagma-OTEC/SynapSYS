/**
* @file ServerManager.h
 * @brief Manages the client's list of saved server connections.
 * @author SashexSRB
 */

#pragma once

#include "src/model/SavedServer.h"

#include <QString>
#include <QVector>

namespace synapsys::network {

    class ServerManager {
    public:
        /** @param filePath Overridable for tests; defaults to saved_servers.json in AppData. */
        explicit ServerManager(const QString& filePath = defaultPath());

        QVector<model::SavedServer> servers() const { return servers_; }

        model::SavedServer add(const QString& name, const QString& host, quint16 port);

        /** Persists an entry with a pre-generated id (used when the id was created before the server's name was known). */
        model::SavedServer addWithId(const QString& id, const QString& name, const QString& host, quint16 port);

        void remove(const QString& id);

        /** @return true if @p id was found, in which case @p out is filled. */
        bool find(const QString& id, model::SavedServer& out) const;

        void setIcon(const QString& id, const QString& iconBase64);

    private:
        QString path;
        QVector<model::SavedServer> servers_;

        static QString defaultPath();
        void load();
        void save() const;
    };

}
