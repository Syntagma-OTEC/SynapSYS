#include "ServerListController.h"
#include "src/ui/Menu.h"
#include "src/media/AvatarCache.h"
#include "src/content/TextSanitize.h"

#include "src/network/SocketManager.h"
#include "src/ui/components/dialogs/AddServerDialog.h"
#include "src/ui/components/delegates/ServerCardDelegate.h"
#include "src/ui/pages/Overlay.h"
#include "ui_loginPage.h"

#include <QMenu>
#include <QSettings>
#include <QUuid>
#include <QCoreApplication>

namespace synapsys::controller {

ServerListController::ServerListController(
    Ui::LoginPage*         ui,
    network::SocketManager* socketManager,
    ui::IUserPrompts*       prompts,
    QMainWindow*            mainWindow,
    QObject*                parent
)
    : QObject(parent),
      ui_(ui),
      socketManager_(socketManager),
      prompts_(prompts),
      mainWindow_(mainWindow)
{
    Q_ASSERT(ui_);
    Q_ASSERT(socketManager_);
    Q_ASSERT(prompts_);
    Q_ASSERT(mainWindow_);

    serverListModel_ = new ui::ServerListModel(serverManager_, this);
}

void ServerListController::connectSignals() {
    ui_->serverListView->setModel(serverListModel_);
    ui_->serverListView->setItemDelegate(new ServerCardDelegate(ui_->serverListView));

    // The decode finishes after paint has returned, so the row needs an explicit
    // repaint or the icon stays blank.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady,
        ui_->serverListView, [this](const QString&) {
            ui_->serverListView->viewport()->update();
    });

    connect(ui_->serverListView->selectionModel(), &QItemSelectionModel::currentChanged,
        this, &ServerListController::onServerSelectionChanged);
    connect(ui_->serverListView, &QListView::customContextMenuRequested,
        this, &ServerListController::onServerContextMenuRequested);

    connect(ui_->btnAddServer, &QPushButton::clicked, this, [this]() {
        auto* dialog = new ui::AddServerDialog;
        connect(dialog, &QDialog::accepted, this, [this, dialog] {
            const network::ServerAddress address = dialog->address();
            if (address.host.isEmpty()) return;

            if (alreadySaved(address)) return;

            pendingAddServerId_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
            pendingAddHost_     = address.host;
            pendingAddPort_     = address.port;

            // Probe-only connection: handshake and trust check, no login/register.
            socketManager_->connectAndAuthenticate(
                pendingAddServerId_, pendingAddHost_, pendingAddPort_,
                network::PostHandshakeAction::None
            );
        });

        // Not a login's: there is none yet.
        ui::OverlayOptions options;
        options.scope = ui::Scope::App;
        ui::Overlay::open(dialog, mainWindow_, options);
    });

    connect(socketManager_, &network::SocketManager::newServerIdentityDiscovered,
        this, [this](const QString& serverId, const QString& serverName, const QString& fingerprint) {
            const bool trusted = prompts_->confirmNewServerIdentity(serverName, fingerprint);

            // Read after the answer: while the question was up, another server
            // may have been added in its place.
            const bool adding = serverId == pendingAddServerId_ && !pendingAddHost_.isEmpty();
            // Listed before the handshake goes on, which sets its icon.
            if (trusted && adding) serverManager_.addWithId(serverId, serverName, pendingAddHost_, pendingAddPort_);

            // The socket has the last word: if the connection that asked has
            // gone meanwhile, nothing was pinned, and the server is not kept.
            const bool pinned = socketManager_->confirmNewServerIdentity(serverId, trusted);
            if (trusted && adding && !pinned) serverManager_.remove(serverId);

            if (pinned && adding) {
                populateServerList();
                int row = serverListModel_->rowForId(serverId);
                if (row >= 0) ui_->serverListView->setCurrentIndex(serverListModel_->index(row));
                socketManager_->disconnectFromServer();
            }

            if (serverId == pendingAddServerId_) {
                pendingAddServerId_.clear();
                pendingAddHost_.clear();
                pendingAddPort_ = 0;
            }
        });

    // The connection that asked has ended: the question can only answer no now.
    connect(socketManager_, &network::SocketManager::serverIdentityQuestionWithdrawn,
        this, [this](const QString&) { prompts_->withdrawServerIdentityQuestion(); });

    connect(socketManager_, &network::SocketManager::serverIdentityChanged,
        this, [this](const QString& serverId, const QString& oldFp, const QString& newFp) {
            model::SavedServer server;
            const QString displayName = serverManager_.find(serverId, server) ? server.name : serverId;

            prompts_->error(
                QCoreApplication::translate("AppController", "messageBox.serverIdentityChanged.title"),
                // One call: a name holding "%2" must not stand in for a fingerprint.
                QCoreApplication::translate("AppController", "messageBox.serverIdentityChanged.body")
                    .arg(displayName, oldFp, newFp)
            );
        });

    // Where an automatic port led this time, for the server's tooltip.
    connect(socketManager_, &network::SocketManager::endpointReached,
        this, [this](const QString& serverId, const QString& host, quint16 port) {
            serverListModel_->setReachedAt(serverId, network::ServerAddress{ host, port }.text());
        });

    // What each handshake says of the server's codes is kept with it, for the register screen.
    connect(socketManager_, &network::SocketManager::serverDetailsUpdated, this, [this](const QString& serverId, bool armed) {
        serverManager_.setApoptosisArmed(serverId, armed);
        if (serverId == selectedServerId()) emit codesStateChanged(armed ? 1 : 0);
    });

    connect(socketManager_, &network::SocketManager::serverIconUpdated, this, [this](const QString& serverId, const QString& iconBase64) {
        // Every handshake says it; the list is rebuilt only for one that changed.
        if (serverManager_.setIcon(serverId, iconBase64)) populateServerList();
    });
    connect(socketManager_, &network::SocketManager::serverNameUpdated, this, [this](const QString& serverId, const QString& name) {
        if (serverManager_.setName(serverId, name)) populateServerList();
    });
}

void ServerListController::populateServerList() {
    serverListModel_->refresh();
    restoreServerSelection();
    emit serversChanged();
}

bool ServerListController::alreadySaved(const network::ServerAddress& address) {
    // An automatic port is its own entry: it may lead elsewhere than any given one.
    for (const auto& s : serverManager_.servers()) {
        if (s.host.compare(address.host, Qt::CaseInsensitive) == 0 && s.port == address.port) {
            prompts_->info(
                QCoreApplication::translate("AppController", "messageBox.serverAlreadyAdded.title"),
                // One call: a name holding "%2" must not take the address's place.
                QCoreApplication::translate("AppController", "messageBox.serverAlreadyAdded.body")
                    .arg(s.name, network::ServerAddress{ s.host, s.port }.text())
            );
            return true;
        }
    }
    return false;
}

void ServerListController::addWhileSignedIn() {
    auto* dialog = new ui::AddServerDialog;
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
        const network::ServerAddress address = dialog->address();
        if (address.host.isEmpty() || alreadySaved(address)) return;

        // No probe: it would end the session. Its identity is asked about at the first connection.
        serverManager_.add(address.text(), address.host, address.port);
        populateServerList();
    });

    ui::OverlayOptions options;
    options.scope = ui::Scope::App;
    ui::Overlay::open(dialog, mainWindow_, options);
}

QString ServerListController::selectedServerId() const {
    QModelIndex idx = ui_->serverListView->currentIndex();
    return idx.isValid() ? idx.data(ui::ServerListModel::IdRole).toString() : QString();
}

void ServerListController::onServerContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = ui_->serverListView->indexAt(pos);
    if (!idx.isValid()) return;

    const QString serverId   = idx.data(ui::ServerListModel::IdRole).toString();
    const QString serverName = idx.data(ui::ServerListModel::NameRole).toString();

    synapsys::ui::Menu menu(mainWindow_);
    QAction* retrustAction = menu.addAction(synapsys::ui::menuIcon(u"shield"),
        QCoreApplication::translate("AppController", "contextAction.clearTrust.text")
    );
    menu.addSeparator();
    QAction* removeAction  = synapsys::ui::Menu::markDanger(menu.addAction(
        QCoreApplication::translate("AppController", "contextAction.removeServer.text")
    ), u"del");

    QAction* chosen = menu.exec(ui_->serverListView->viewport()->mapToGlobal(pos));

    Q_UNUSED(serverName);
    if (chosen == removeAction) removeServer(serverId);
    else if (chosen == retrustAction) clearTrust(serverId);
}

bool ServerListController::removeServer(const QString& serverId) {
    model::SavedServer server;
    if (!serverManager_.find(serverId, server)) return false;
    const QString serverName = text::serverName(server.name.isEmpty() ? server.host : server.name);

    const bool confirmed = prompts_->confirm(
        QCoreApplication::translate("AppController", "messageBox.removeServer.title"),
        QCoreApplication::translate("AppController", "messageBox.removeServer.body")
            .arg(serverName)
    );
    if (!confirmed) return false;

    serverManager_.remove(serverId);
    socketManager_->forgetServerIdentity(serverId);
    emit serverRemoved(serverId);
    populateServerList();
    return true;
}

void ServerListController::clearTrust(const QString& serverId) {
    model::SavedServer server;
    if (!serverManager_.find(serverId, server)) return;
    const QString serverName = text::serverName(server.name.isEmpty() ? server.host : server.name);

    const bool confirmed = prompts_->confirm(
        QCoreApplication::translate("AppController", "messageBox.retrustServer.title"),
        QCoreApplication::translate("AppController", "messageBox.retrustServer.body")
            .arg(serverName)
    );
    if (!confirmed) return;

    socketManager_->forgetServerIdentity(serverId);
    prompts_->info(
        QCoreApplication::translate("AppController", "messageBox.trustCleared.title"),
        QCoreApplication::translate("AppController", "messageBox.trustCleared.body")
            .arg(serverName)
    );
}

void ServerListController::onServerSelectionChanged(const QModelIndex& current, const QModelIndex& previous) {
    Q_UNUSED(previous)

    if (!current.isValid()) {
        // Something invalidated the selection (model refresh, failed login, etc).
        // Put it back instead of leaving the user with nothing selected.
        if (!lastSelectedServerId_.isEmpty()) {
            restoreServerSelection();
        }

        if (!ui_->serverListView->currentIndex().isValid()) emit serverSelected(QString());
        return;
    }

    lastSelectedServerId_ = current.data(ui::ServerListModel::IdRole).toString();
    emit serverSelected(current.data(ui::ServerListModel::NameRole).toString());

    model::SavedServer saved;
    emit codesStateChanged(serverManager_.find(lastSelectedServerId_, saved) ? saved.apoptosis : -1);

    QSettings settings;
    settings.setValue(kLastServerSettingsKey, lastSelectedServerId_);
}

void ServerListController::restoreServerSelection() {
    QString idToRestore = lastSelectedServerId_;

    if (idToRestore.isEmpty()) {
        QSettings settings;
        idToRestore = settings.value(kLastServerSettingsKey).toString();
    }

    if (idToRestore.isEmpty()) return;

    int row = serverListModel_->rowForId(idToRestore);
    if (row >= 0) {
        ui_->serverListView->setCurrentIndex(serverListModel_->index(row));
        lastSelectedServerId_ = idToRestore;
    }
}

} // namespace synapsys::controller