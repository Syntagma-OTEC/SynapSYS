/**
 * @file ServerListModel.h
 * @brief List model over ServerManager's saved servers, for the server rail down the window's left edge.
 * @author SashexSRB
 */
#pragma once

#include <QAbstractListModel>
#include <QCoreApplication>
#include <QHash>
#include "src/network/ServerAddress.h"
#include "src/store/ServerManager.h"
#include "src/ui/base/PlainText.h"

namespace synapsys::ui {
    /**
     * @class ServerListModel
     * @brief Exposes ServerManager's entries as rows for the server rail.
     */
    class ServerListModel : public QAbstractListModel {
        Q_OBJECT
    public:
        /** @brief Data roles carried by each server row. */
        enum Roles {
            IdRole = Qt::UserRole + 1, ///< The entry's identifier.
            NameRole,                  ///< Its display name.
            IconRole,                  ///< Its icon as base64.
            HostRole,                  ///< Its hostname or address.
            PortRole,                  ///< Its port.
        };

        /**
         * @brief Builds the model over a saved-server store.
         * @param manager The store to read from, outliving this model.
         * @param parent Qt parent object.
         */
        explicit ServerListModel(network::ServerManager& manager, QObject* parent = nullptr)
            : QAbstractListModel(parent), manager_(manager) {
        }

        /**
         * @brief How many servers the model holds.
         * @param parent Unused; the model is flat.
         * @return The row count.
         */
        int rowCount(const QModelIndex& parent = QModelIndex()) const override {
            Q_UNUSED(parent)
            return servers_.size();
        }

        /**
         * @brief The data for one server and role.
         * @param index The server wanted.
         * @param role The data role wanted.
         * @return The value, or an invalid variant.
         */
        QVariant data(const QModelIndex& index, int role) const override {
            if (!index.isValid() || index.row() >= servers_.size()) return QVariant();
            const auto& s = servers_.at(index.row());
            switch (role) {
                case IdRole:    return s.id;
                case NameRole:  return s.name;
                case IconRole:  return s.iconBase64;
                case HostRole:  return s.host;
                case PortRole:  return s.port;
                case Qt::ToolTipRole: return toolTipFor(s);
                default: return QVariant();
            }
        }

        /**
         * @brief Notes where a server was reached, shown in its tooltip.
         *
         * Only kept for a server whose port is automatic; a given one is
         * where it was reached anyway.
         *
         * @param id The entry's identifier.
         * @param endpoint The host and port connected to, as text.
         */
        void setReachedAt(const QString& id, const QString& endpoint) {
            const int row = rowForId(id);
            if (row < 0 || servers_.at(row).port != 0) return;

            reachedAt_.insert(id, endpoint);
            emit dataChanged(index(row), index(row), { Qt::ToolTipRole });
        }

        /** @brief Re-reads the whole list from the store. */
        void refresh() {
            beginResetModel();
            servers_ = manager_.servers();
            endResetModel();
        }

        /**
         * @brief The entry behind one row.
         * @param row The row wanted.
         * @return The entry, default-constructed if the row is out of range.
         */
        model::SavedServer at(int row) const {
            return row >= 0 && row < servers_.size() ? servers_.at(row) : model::SavedServer();
        }

        /**
         * @brief The row holding a given entry.
         * @param id The entry's identifier.
         * @return Its row, or -1 if the list does not hold it.
         */
        int rowForId(const QString& id) const {
            for (int i = 0; i < servers_.size(); ++i)
                if (servers_.at(i).id == id) return i;

            return -1;
        }
    private:
        /** @brief The address a server was saved with, and where an automatic port led. */
        QVariant toolTipFor(const model::SavedServer& s) const {
            const QString address = network::ServerAddress{ s.host, s.port }.text();
            const QString reached = reachedAt_.value(s.id);

            // One call: the address must not stand in for the endpoint.
            const QString text = reached.isEmpty() || reached == address
                ? address
                : QCoreApplication::translate("ServerListModel", "tooltip.reachedAt").arg(address, reached);
            return plainToolTip(text);
        }

        /** @brief Where each server with an automatic port was last reached. */
        QHash<QString, QString> reachedAt_;

        /** @brief The saved-server store this model reads from. */
        network::ServerManager& manager_;

        /** @brief The entries as of the last refresh(). */
        QVector<model::SavedServer> servers_;
    };
}