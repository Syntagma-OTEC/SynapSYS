/**
 * @file ServerListController.h
 * @brief Owns the saved-server list, trust decisions, and connection probing.
 * @author SashexSRB
 *
 * Owns the ServerManager outright: the single place server identity and trust
 * state lives.
 */

#pragma once

#include <QObject>
#include <QString>
#include <QMainWindow>

#include "src/network/ServerAddress.h"
#include "src/network/ServerManager.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/ui/components/models/ServerListModel.h"

namespace synapsys::network { class SocketManager; }

QT_BEGIN_NAMESPACE
namespace Ui { class LoginPage; }
QT_END_NAMESPACE

namespace synapsys::controller {

/**
 * @class ServerListController
 * @brief Manages saved servers, the server list UI, and TOFU trust prompts.
 */
class ServerListController : public QObject {
    Q_OBJECT
public:
    /**
     * @brief Builds the controller and loads the saved servers.
     * @param ui Qt Designer UI pointer for direct widget access.
     * @param socketManager The connection to the server.
     * @param prompts How the user is asked questions.
     * @param mainWindow Parent window for dialogs.
     * @param parent Qt parent object.
     */
    explicit ServerListController(
        Ui::LoginPage*         ui,
        network::SocketManager* socketManager,
        ui::IUserPrompts*       prompts,
        QMainWindow*            mainWindow,
        QObject*                parent = nullptr
    );

    /** @brief Connects SocketManager's and the server list view's signals. Call once. */
    void connectSignals();

    /** @brief Refreshes the server list model and restores the prior selection. */
    void populateServerList();

    /**
     * @brief The saved server currently selected.
     * @return Its id, or empty if none is selected.
     */
    QString selectedServerId() const;

    /**
     * @brief The saved-server store.
     * @return A reference to it, valid for this controller's lifetime.
     */
    network::ServerManager& serverManager() { return serverManager_; }

    /**
     * @brief "Add a server…" while signed in: asks for the address and saves it, unchecked.
     *
     * Checking it would take the one connection, and the session with it: its
     * identity is asked about at the first connection instead, as after
     * "Clear trust". Listed under its address until that connection names it.
     */
    void addWhileSignedIn();

    /** @brief Asks, then removes a saved server, its trust and what was kept to sign in to it. @return Whether it went. */
    bool removeServer(const QString& serverId);

    /** @brief Asks, then forgets the identity trusted for a saved server: the next connection asks again. */
    void clearTrust(const QString& serverId);

public slots:
    /**
     * @brief Opens the server list's context menu.
     * @param pos Where the menu was asked for, in view coordinates.
     */
    void onServerContextMenuRequested(const QPoint& pos);

    /**
     * @brief Remembers the newly selected server.
     * @param current The row now selected.
     * @param previous The row that was selected before.
     */
    void onServerSelectionChanged(const QModelIndex& current, const QModelIndex& previous);

signals:
    /**
     * @brief Another server was chosen, or none is any more.
     * @param name Its display name; empty when none is chosen.
     */
    void serverSelected(const QString& name);

    /**
     * @brief What is known of the chosen server's Apoptosis Codes changed, or another server was chosen.
     * @param state 1 armed, 0 off, -1 not known yet (never reached since it was asked).
     */
    void codesStateChanged(int state);

    /** @brief A saved server was removed from the list; what was kept for it goes too. */
    void serverRemoved(const QString& serverId);

    /** @brief The list of saved servers changed: one added, removed, renamed or given a new icon. */
    void serversChanged();

private:
    /** @brief Qt Designer UI pointer for direct widget access. */
    Ui::LoginPage*         ui_;

    /** @brief The connection to the server. */
    network::SocketManager* socketManager_;

    /** @brief How the user is asked questions. */
    ui::IUserPrompts*       prompts_;

    /** @brief Parent window for dialogs. */
    QMainWindow*            mainWindow_;

    /** @brief The saved-server store, owned here. */
    network::ServerManager serverManager_;

    /** @brief Model backing the server list view. */
    ui::ServerListModel*   serverListModel_ = nullptr;

    /**
     * @brief Id of a server being probed by "Add Server".
     *
     * Tells the newServerIdentityDiscovered handler whether to persist a new
     * entry once the probe succeeds.
     */
    QString pendingAddServerId_;

    /** @brief Host of the server being probed. */
    QString pendingAddHost_;

    /** @brief Port of the server being probed, 0 for automatic. */
    quint16 pendingAddPort_ = 0;

    /** @brief The selection to restore after the list is repopulated. */
    QString lastSelectedServerId_;

    /** @brief Where the last selection is persisted. */
    static constexpr auto kLastServerSettingsKey = "ui/lastSelectedServer";

    /** @brief Re-selects @ref lastSelectedServerId_ if it is still in the list. */
    void restoreServerSelection();

    /** @return Whether a saved server is at @p address already; if so the user is told which. */
    bool alreadySaved(const network::ServerAddress& address);
};

} // namespace synapsys::controller