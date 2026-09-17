/**
 * @file ServerListController.h
 * @brief Owns the saved-server list, TOFU trust decisions, and server connection probing.
 * @author SashexSRB
 *
 * Extracted from AppController's server-list cluster (stage 4). Now owns the
 * ServerManager instance outright (previously an AppController member) — this
 * is the single place server identity/trust state lives.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QMainWindow>

#include "src/network/ServerManager.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/components/models/ServerListModel.h"

namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

namespace synapsys::controller {

/**
 * @class ServerListController
 * @brief Manages saved servers, the server list UI, and TOFU trust prompts.
 */
class ServerListController : public QObject {
    Q_OBJECT
public:
    explicit ServerListController(
        Ui::MainWindow*         ui,
        network::SocketManager* socketManager,
        ui::IUserPrompts*       prompts,
        QMainWindow*            mainWindow,
        QObject*                parent = nullptr
    );

    /** @brief Connects to SocketManager's/the server list view's server-relevant signals. Call once. */
    void connectSignals();

    /** @brief Refreshes the server list model and restores the prior selection. */
    void populateServerList();

    /** @brief Id of the currently selected saved server, or empty if none. */
    QString selectedServerId() const;

    network::ServerManager& serverManager() { return serverManager_; }

public slots:
    void onServerContextMenuRequested(const QPoint& pos);
    void onServerSelectionChanged(const QModelIndex& current, const QModelIndex& previous);

private:
    Ui::MainWindow*         ui_;
    network::SocketManager* socketManager_;
    ui::IUserPrompts*       prompts_;
    QMainWindow*            mainWindow_;

    network::ServerManager serverManager_;
    ui::ServerListModel*   serverListModel_ = nullptr;

    // Tracks an in-progress "Add Server" probe so the newServerIdentityDiscovered
    // handler knows whether to persist a new SavedServer entry afterward.
    QString pendingAddServerId_;
    QString pendingAddHost_;
    quint16 pendingAddPort_ = 0;

    QString lastSelectedServerId_;
    static constexpr auto kLastServerSettingsKey = "ui/lastSelectedServer";

    void restoreServerSelection();
};

} // namespace synapsys::controller