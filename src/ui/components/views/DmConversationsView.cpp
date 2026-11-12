#include "DmConversationsView.h"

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

    connect(this, &QTreeView::clicked, this, [this](const QModelIndex& idx) {
        if (!idx.isValid()) return;

        QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
        if (peerUserId.isEmpty()) return;

        // A held request is not a conversation yet: picking it is the way to verify and accept it.
        if (idx.data(DmConversationsModel::SessionStateRole).toInt() == static_cast<int>(DmConversationsModel::SessionState::Held)) {
            emit heldRequestSelected(peerUserId);
            return;
        }
        emit conversationSelected(peerUserId);
    });

    connect(this, &QTreeView::customContextMenuRequested, this, &DmConversationsView::onContextMenuRequested);
}

void DmConversationsView::setConversationsModel(DmConversationsModel* model) {
    setModel(model);

    // The total, for the switch above the list, whenever any count may have moved.
    auto recount = [this, model] { emit unreadTotalChanged(model->totalUnread()); };
    connect(model, &QAbstractItemModel::dataChanged, this, recount);
    connect(model, &QAbstractItemModel::rowsInserted, this, recount);
    connect(model, &QAbstractItemModel::rowsRemoved, this, recount);
    connect(model, &QAbstractItemModel::modelReset, this, recount);
}

void DmConversationsView::onContextMenuRequested(const QPoint& pos) {
    QModelIndex idx = indexAt(pos);
    if (!idx.isValid()) return;

    QString peerUserId = idx.data(DmConversationsModel::PeerUserIdRole).toString();
    if (peerUserId.isEmpty()) return;

    // A held request: verify it, or decline it; nothing else is there yet (17b).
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
    QAction* historyAction = menu.addAction(menuIcon(u"history"), QCoreApplication::translate("DmConversationsView",
        ephemeral ? "action.historyOn.text" : "action.historyOff.text"));
    historyAction->setEnabled(active);
    QAction* exportAction = menu.addAction(menuIcon(u"export"), QCoreApplication::translate("DmConversationsView", "action.exportConversation.text"));
    // Only what is saved can be exported, so not while any of it is ephemeral.
    exportAction->setEnabled(active && !ephemeral);
    QAction* verifyAction = menu.addAction(menuIcon(u"key"), QCoreApplication::translate("DmConversationsView", "action.verifyIdentity.text"));
    synapsys::ui::notify::addDmMuteEntry(menu, peerUserId);
    menu.addSeparator();
    QAction* endAction = menu.addAction(menuIcon(u"logout"), QCoreApplication::translate("DmConversationsView", "action.endSession.text"));
    // Deleting goes last, in red.
    menu.addSeparator();
    QAction* deleteHistoryAction = synapsys::ui::Menu::markDanger(
        menu.addAction(QCoreApplication::translate("DmConversationsView", "action.deleteHistory.text")), u"del");

    QAction* chosen = menu.exec(viewport()->mapToGlobal(pos));
    if (chosen == historyAction) {
        emit historyModeRequested(peerUserId, ephemeral);
    } else if (chosen == exportAction) {
        emit exportRequested(peerUserId);
    } else if (chosen == deleteHistoryAction) {
        emit deleteHistoryRequested(peerUserId);
    } else if (chosen == endAction) {
        emit endSessionRequested(peerUserId);
    } else if (chosen == verifyAction) {
        emit verifyIdentityRequested(peerUserId);
    }
}
