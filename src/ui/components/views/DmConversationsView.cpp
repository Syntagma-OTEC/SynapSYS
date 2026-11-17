#include "DmConversationsView.h"
#include "src/ui/components/elements/Friends/FriendMenu.h"
#include "src/network/FirstContactStore.h"
#include "src/network/PeerRef.h"

#include "src/ui/Menu.h"
#include "src/ui/components/delegates/DmConversationsDelegate.h"
#include "src/ui/NotifyMenus.h"
#include "src/utils/AvatarCache.h"

#include <QMenu>
#include <QCoreApplication>

DmConversationsView::DmConversationsView(QWidget* parent) : QTreeView(parent) {
    setRootIsDecorated(false);
    setHeaderHidden(true);
    setIndentation(0);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setContextMenuPolicy(Qt::CustomContextMenu);
    setMouseTracking(true);
    setItemDelegate(new DmConversationsDelegate(this));

    // Pictures decode off the paint thread; each one landing is worth a repaint.
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, viewport(), [this](const QString&) { viewport()->update(); });
    connect(&AvatarCache::instance(), &AvatarCache::framesAdvanced, viewport(), qOverload<>(&QWidget::update));

    // A held request's preview, opened after it came (17g-2), is worth a repaint too.
    connect(&synapsys::network::FirstContactStore::instance(), &synapsys::network::FirstContactStore::heldChanged,
            viewport(), qOverload<>(&QWidget::update));

    connect(this, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
        if (!idx.isValid()) return;

        QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
        if (peerUserId.isEmpty()) return;

        // A held request is not a conversation yet: picking it is the way to verify and accept it. One from a
        // linked server (17g-2) offers Accept and Delete right at its row, never a question that pops up.
        if (idx.data(DmConversationsModel::SessionStateRole).toInt() == static_cast<int>(DmConversationsModel::SessionState::Held)) {
            if (synapsys::network::peer::isRemote(peerUserId)) {
                remoteHeldMenu(peerUserId, viewport()->mapToGlobal(visualRect(idx).bottomLeft()));
                return;
            }
            emit heldRequestSelected(peerUserId);
            return;
        }
        emit conversationSelected(peerUserId);
    });

    connect(this, &QTreeView::customContextMenuRequested, this, &DmConversationsView::onContextMenuRequested);
}

void DmConversationsView::setConversationsModel(DmConversationsModel* model) {
    setModel(model);

    // The total, for the switch above the list, whenever any count may have moved. Held requests are not rows of
    // the list (17g-2b): the Requests view shows them.
    auto recount = [this, model] {
        refreshHeldRows();
        emit unreadTotalChanged(model->totalUnread());
    };
    connect(model, &QAbstractItemModel::dataChanged, this, recount);
    connect(model, &QAbstractItemModel::rowsInserted, this, recount);
    connect(model, &QAbstractItemModel::rowsRemoved, this, recount);
    connect(model, &QAbstractItemModel::modelReset, this, recount);
}

void DmConversationsView::refreshHeldRows() {
    QAbstractItemModel* m = model();
    if (!m) return;

    // Each row hidden while it is a held request, shown again once it is a conversation.
    int held = 0;
    for (int row = 0; row < m->rowCount(); ++row) {
        const bool isHeld = m->index(row, 0).data(DmConversationsModel::SessionStateRole).toInt()
                            == static_cast<int>(DmConversationsModel::SessionState::Held);
        held += isHeld;
        if (isRowHidden(row, QModelIndex()) != isHeld) setRowHidden(row, QModelIndex(), isHeld);
    }
    if (held != heldCount_) {
        heldCount_ = held;
        emit heldCountChanged(held);
    }
}

QStringList DmConversationsView::heldPeers() const {
    QStringList out;
    const QAbstractItemModel* m = model();
    for (int row = 0; m && row < m->rowCount(); ++row) {
        const QModelIndex index = m->index(row, 0);
        if (index.data(DmConversationsModel::SessionStateRole).toInt() == static_cast<int>(DmConversationsModel::SessionState::Held))
            out << index.data(DmConversationsModel::PeerUserIdRole).toString();
    }
    return out;
}

void DmConversationsView::remoteHeldMenu(const QString& peerUserId, const QPoint& globalPos) {
    synapsys::ui::Menu menu(this);
    QAction* accept = menu.addAction(synapsys::ui::menuIcon(u"check"),
                                     QCoreApplication::translate("DmConversationsView", "action.acceptRequest.text"));
    menu.addSeparator();
    QAction* remove = synapsys::ui::Menu::markDanger(
        menu.addAction(QCoreApplication::translate("DmConversationsView", "action.deleteRequest.text")), u"del");
    QAction* chosen = menu.exec(globalPos);
    if (chosen == accept) emit heldRequestAccepted(peerUserId);
    else if (chosen == remove) emit heldRequestDeclined(peerUserId);
}

void DmConversationsView::onContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = indexAt(pos);
    if (!idx.isValid()) return;

    QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
    if (peerUserId.isEmpty()) return;

    // A held request: verify it, or decline it; nothing else is there yet (17b). From a linked server: Accept or Delete.
    if (idx.data(DmConversationsModel::SessionStateRole).toInt() == static_cast<int>(DmConversationsModel::SessionState::Held)
        && synapsys::network::peer::isRemote(peerUserId)) {
        remoteHeldMenu(peerUserId, viewport()->mapToGlobal(pos));
        return;
    }
    if (idx.data(DmConversationsModel::SessionStateRole).toInt() == static_cast<int>(DmConversationsModel::SessionState::Held)) {
        synapsys::ui::Menu menu(this);
        QAction* verify = menu.addAction(synapsys::ui::menuIcon(u"shield"),
                                         QCoreApplication::translate("DmConversationsView", "action.verifyToAccept.text"));
        menu.addSeparator();
        QAction* decline = synapsys::ui::Menu::markDanger(
            menu.addAction(QCoreApplication::translate("DmConversationsView", "action.declineRequest.text")), u"del");
        QAction* chosen = menu.exec(viewport()->mapToGlobal(pos));
        if (chosen == verify) emit heldRequestSelected(peerUserId);
        else if (chosen == decline) emit heldRequestDeclined(peerUserId);
        return;
    }

    // Offered only for a conversation that is running: a switch or a save
    // notice travels inside it.
    const bool active = idx.data(DmConversationsModel::SessionStateRole).toInt()
                        == static_cast<int>(DmConversationsModel::SessionState::Active);
    const bool ephemeral = idx.data(DmConversationsModel::EphemeralRole).toBool();

    using synapsys::ui::menuIcon;
    synapsys::ui::Menu menu(this);

    // A request one sent and nobody answered yet (17g-3b): only what makes sense before an answer. Saving history,
    // exporting and deleting history wait for a conversation; Cancel request takes everything the request kept.
    const bool pending = idx.data(DmConversationsModel::SessionStateRole).toInt()
                         == static_cast<int>(DmConversationsModel::SessionState::Pending);
    QAction* historyAction = nullptr;
    QAction* exportAction = nullptr;
    if (!pending) {
        historyAction = menu.addAction(menuIcon(u"history"), QCoreApplication::translate("DmConversationsView",
            ephemeral ? "action.historyOn.text" : "action.historyOff.text"));
        historyAction->setEnabled(active);
        exportAction = menu.addAction(menuIcon(u"export"), QCoreApplication::translate("DmConversationsView", "action.exportConversation.text"));
        // Only what is saved can be exported, so not while any of it is ephemeral.
        exportAction->setEnabled(active && !ephemeral);
    }
    QAction* verifyAction = menu.addAction(menuIcon(u"key"), QCoreApplication::translate("DmConversationsView", "action.verifyIdentity.text"));
    synapsys::ui::notify::addDmMuteEntry(menu, peerUserId);

    // Add friend (17h): hidden for a friend, for oneself and for a server that does not understand it. Its action is
    // its own; the menu's answer below never names it.
    synapsys::ui::friends::addEntryForPeer(menu, peerUserId, QString());
    menu.addSeparator();
    QAction* endAction = menu.addAction(menuIcon(pending ? u"close" : u"logout"),
                                        QCoreApplication::translate("DmConversationsView", pending ? "action.cancelRequest.text"
                                                                                                   : "action.endSession.text"));
    // Deleting goes last, in red.
    QAction* deleteHistoryAction = nullptr;
    if (!pending) {
        menu.addSeparator();
        deleteHistoryAction = synapsys::ui::Menu::markDanger(
            menu.addAction(QCoreApplication::translate("DmConversationsView", "action.deleteHistory.text")), u"del");
    }

    QAction* chosen = menu.exec(viewport()->mapToGlobal(pos));
    if (!chosen) return;
    if (chosen == historyAction) {
        emit historyModeRequested(peerUserId, ephemeral);
    } else if (chosen == exportAction) {
        emit exportRequested(peerUserId);
    } else if (chosen == deleteHistoryAction) {
        emit deleteHistoryRequested(peerUserId);
    } else if (chosen == endAction) {
        if (pending) emit cancelRequestRequested(peerUserId);
        else emit endSessionRequested(peerUserId);
    } else if (chosen == verifyAction) {
        emit verifyIdentityRequested(peerUserId);
    }
}
