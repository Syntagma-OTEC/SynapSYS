/**
 * @file PlexusUiController.cpp
 * @brief Implementation of PlexusUiController.h.
 * @author SashexSRB
 */

#include "PlexusUiController.h"

#include "src/controllers/UiController.h"
#include "src/controllers/dm/DmConversationController.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/controllers/dm/FirstContactController.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/dm/PlexusUi.h"
#include "src/network/BlockedUsers.h"
#include "src/network/FirstContactStore.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/session/ClientSession.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/ui/components/delegates/DmConversationsDelegate.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/ui/components/dialogs/NewMessageDialog.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/components/elements/Plexus/RemoteProfilePanel.h"
#include "src/ui/components/elements/Plexus/RequestsView.h"
#include "src/ui/components/elements/Sidebar/MessagesList.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/ui/components/models/DmConversationsModel.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/pages/Overlay.h"
#include "ui_chatPage.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QPushButton>
#include <QDateTime>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>

#include <algorithm>

namespace synapsys::controller {

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("PlexusUiController", key);
    }
}

PlexusUiController::PlexusUiController(session::ClientSession* session, DmSessionController* sessions, DmMessageController* messages,
                                       DmConversationController* conversations, FirstContactController* firstContact,
                                       UiController* ui, UsersTreeModel* members, QObject* parent)
    : QObject(parent), session_(session), sessions_(sessions), messages_(messages), conversations_(conversations),
      firstContact_(firstContact), ui_(ui), members_(members) {}

void PlexusUiController::connectSignals() {
    ChatPage* page = ui_->chatPage();
    MessagesList* list = page->messagesList();
    RequestsView* requests = page->requestsView();
    DmConversationsView* conversationsView = page->form()->dmConversationsView;

    // New message on the right of the middle header while the Messages tab is chosen (the user's call over the
    // board, 17g-3b); Requests stays a row of the list.
    connect(page->channelBar(), &ChannelBar::newMessageClicked, this, &PlexusUiController::openNewMessage);
    auto showNew = [page] {
        page->channelBar()->setNewMessageButton(page->sidebarSwitch()->page() == SidebarSwitch::Page::Messages);
    };
    connect(page->sidebarSwitch(), &SidebarSwitch::pageChanged, this, showNew);
    showNew();
    connect(list, &MessagesList::requestsClicked, this, &PlexusUiController::openRequests);
    connect(page, &ChatPage::requestsShownChanged, list, &MessagesList::setRequestsChosen);

    // The Requests view: its cards follow the held requests, their previews and names.
    connect(conversationsView, &DmConversationsView::heldCountChanged, this, &PlexusUiController::refreshRequests);
    connect(&network::FirstContactStore::instance(), &network::FirstContactStore::heldChanged, this, &PlexusUiController::refreshRequests);
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::namesChanged, this, &PlexusUiController::refreshLinks);
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, &PlexusUiController::refreshLinks);
    connect(requests, &RequestsView::acceptRequested, sessions_, &DmSessionController::acceptRemoteHeld);
    connect(requests, &RequestsView::deleteRequested, sessions_, &DmSessionController::declineHeld);
    connect(requests, &RequestsView::declineRequested, sessions_, &DmSessionController::declineHeld);
    connect(requests, &RequestsView::verifyRequested, firstContact_, &FirstContactController::verifyHeld);
    connect(requests, &RequestsView::settingsRequested, this, &PlexusUiController::requestSettingsWanted);
    connect(requests, &RequestsView::blockRequested, this, [this](const QString& peer) { ui_->requestBlockChangeKey(peer, true); });

    // A linked server's person blocked (here or on another device): their held request goes, silently, as Delete does;
    // the open conversation's panel says Unblock.
    connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, [this](const QString& id) {
        // One person, or the whole list (the login's: blocks made on another device meanwhile): every held request
        // from a linked server's person now blocked.
        QStringList senders;
        if (!id.isEmpty()) senders << id;
        else
            for (const network::FirstContactStore::HeldRequest& h : network::FirstContactStore::instance().held()) senders << h.fromUserId;
        for (const QString& peer : std::as_const(senders))
            if (plexusui::dropHeldOnBlock(network::peer::isRemote(peer), network::BlockedUsers::instance().contains(peer),
                                          network::FirstContactStore::instance().heldFrom(peer).has_value()))
                sessions_->declineHeld(peer);
        refreshConversation();
    });

    // A linked server's person's rows: their server's badge on the picture, and what waits for them under the name.
    if (auto* rows = qobject_cast<DmConversationsDelegate*>(conversationsView->itemDelegate())) {
        rows->setServerOf([this](const QString& peer) { return aliasOf(peer); });
        rows->setPictureOf([](const QString& peer) { return pictureHashOf(peer); });
        rows->setRowLine([this](const QString& peer) {
            // What waits counts once it has waited plexusui::kWaitShownMs (17h-fix): a send delivered sooner shows nothing.
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            int queued = 0;
            for (const dmwire::SendStates::Entry& e : messages_->sendStates().messagesTo(peer)) {
                if (e.state != dmwire::SendState::Queued) continue;
                if (plexusui::waitShown(e.sentMs, now)) ++queued;
                else waitLater(e.sentMs);
            }
            const plexusui::RowLine line = plexusui::rowLine(queued, linkUp(peer), sessions_->requestOutstanding(peer));
            DmConversationsDelegate::RowLine out;
            // One call each: an alias holding "%2" stays an alias.
            if (line.kind == plexusui::RowLine::Kind::Waiting) {
                out.text = text("label.waitingRow").arg(aliasOf(peer), QString::number(line.count));
                out.warning = true;
            } else if (line.kind == plexusui::RowLine::Kind::RequestSent) {
                out.text = text("label.requestSent");
            }
            return out;
        });
    }

    // Messages: their author's server after the name, and a send's state line with Retry.
    auto* delegate = qobject_cast<UiMessageDelegate*>(page->form()->listMessages->itemDelegate());
    if (delegate) {
        delegate->setRemoteAuthor([this](quint64 id) -> std::optional<UiMessageDelegate::RemoteAuthor> {
            const QString peer = session_->currentDmPeerId();
            if (!network::peer::isRemoteNumber(id) || !network::peer::isRemote(peer) || network::peer::numericId(peer) != id)
                return std::nullopt;
            // Their display name (17g-3), always beside name@alias: a display name alone could be anyone's.
            return UiMessageDelegate::RemoteAuthor{ nameShown(peer), network::PlexusPeersStore::instance().shownName(peer),
                                                    aliasOf(peer), pictureHashOf(peer), false, {}, {}, {} };
        });
        delegate->setSendLine([this](const QModelIndex& index) {
            UiMessageDelegate::SendLineView view;
            const QString peer = session_->currentDmPeerId();
            if (!network::peer::isRemote(peer)) return view;
            const auto state = static_cast<dmwire::SendState>(index.data(UiMessageModel::SendStateRole).toInt());
            view.kind = static_cast<UiMessageDelegate::SendLineKind>(plexusui::sendLine(state, linkUp(peer)));
            view.alias = aliasOf(peer);
            // "Waiting for <server>" only once the send has waited plexusui::kWaitShownMs (17h-fix).
            if (view.kind == UiMessageDelegate::SendLineKind::Waiting) {
                const auto entry = messages_->sendStates().entryOfMessage(peer, index.data(UiMessageModel::MessageIdRole).toString());
                if (entry && !plexusui::waitShown(entry->sentMs, QDateTime::currentMSecsSinceEpoch())) {
                    waitLater(entry->sentMs);
                    view.kind = UiMessageDelegate::SendLineKind::None;
                    return view;
                }
            }
            if (view.kind == UiMessageDelegate::SendLineKind::NotSent) {
                // Why, in words; the server's error word in brackets. One call each: an alias holding "%2" stays one.
                const auto entry = messages_->sendStates().entryOfMessage(peer, index.data(UiMessageModel::MessageIdRole).toString());
                // Never a Retry that cannot work: a closed conversation, or a file reason no second try mends.
                view.retry = !conversations_->isClosed(peer)
                          && !(entry && entry->state == dmwire::SendState::Refused && !plexuspeople::retryHelps(entry->error));
                if (entry && entry->state == dmwire::SendState::Expired) {
                    view.error = text("tooltip.notSentExpired").arg(view.alias);
                } else if (entry && !entry->error.isEmpty()) {
                    // The file reasons in words (17g-3); anything else as before, the code in brackets.
                    switch (plexuspeople::notSentOf(entry->error)) {
                        case plexuspeople::NotSent::FileMissing:  view.error = text("tooltip.notSentFileMissing").arg(view.alias); break;
                        case plexuspeople::NotSent::FileTooLarge: view.error = text("tooltip.notSentFileTooLarge").arg(view.alias); break;
                        case plexuspeople::NotSent::FilesFull:    view.error = text("tooltip.notSentFilesFull").arg(view.alias); break;
                        case plexuspeople::NotSent::FileInvalid:  view.error = text("tooltip.notSentFileInvalid"); break;
                        case plexuspeople::NotSent::Busy:         view.error = text("tooltip.notSentBusy").arg(view.alias); break;
                        case plexuspeople::NotSent::Refused:      view.error = text("tooltip.notSentRefused").arg(view.alias, entry->error); break;
                    }
                }
            }
            return view;
        });
        connect(delegate, &UiMessageDelegate::retryRequested, this, [this](const QString& messageId) {
            messages_->retrySend(session_->currentDmPeerId(), messageId);
        });
    }

    // A send's state changed: the rows that count what waits, and the composer of a request whose first message went.
    connect(messages_, &DmMessageController::sendStateChanged, this, [this, conversationsView](const QString& peer, const QString&, int) {
        conversationsView->viewport()->update();
        if (peer == session_->currentDmPeerId()) conversations_->refreshDmComposerState();
    });
    conversations_->setRequestOutstanding([this](const QString& peer) { return sessions_->requestOutstanding(peer); });

    // The open conversation: its header's chip and info button, its panel, its state lines.
    auto later = [this] { QMetaObject::invokeMethod(this, &PlexusUiController::refreshConversation, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(conversations_->model(), &QAbstractItemModel::dataChanged, this, later);

    profile_ = new RemoteProfilePanel(page);
    page->addSidePanel(profile_);

    // Its foot (17g-3b): the person's contact link, only once verified; their block, with the confirm pop-up first.
    connect(profile_, &RemoteProfilePanel::copyLinkClicked, this, [this] {
        const QString link = firstContact_->linkFor(session_->currentDmPeerId());
        if (link.isEmpty()) return;
        QApplication::clipboard()->setText(link);
        profile_->showCopied();
    });
    connect(profile_, &RemoteProfilePanel::cancelRequestClicked, this, [this] {
        const QString peer = session_->currentDmPeerId();
        if (network::peer::isRemote(peer)) sessions_->askCancelRequest(peer);
    });
    connect(profile_, &RemoteProfilePanel::blockClicked, this, [this](bool block) {
        const QString peer = session_->currentDmPeerId();
        if (network::peer::isRemote(peer)) ui_->requestBlockChangeKey(peer, block);
    });

    // A linked server's icon on its badge where it has one (17g-3); a picture decoded off the paint is drawn again.
    ui::plexus::setIconSource([](const QString& serverName) {
        const auto server = network::PlexusPeersStore::instance().byAlias(serverName);
        return server ? server->iconHash : QString();
    });
    waitShown_ = new QTimer(this);
    waitShown_->setSingleShot(true);
    connect(waitShown_, &QTimer::timeout, this, [this] {
        ui_->chatPage()->form()->dmConversationsView->viewport()->update();
        ui_->getMessageModel()->refreshSendStates();
    });

    repaintSoon_ = new QTimer(this);
    repaintSoon_->setSingleShot(true);
    repaintSoon_->setInterval(30);
    connect(repaintSoon_, &QTimer::timeout, this, &PlexusUiController::repaintPictures);
    connect(&AvatarCache::instance(), &AvatarCache::avatarReady, this, &PlexusUiController::picturesStored);
    connect(page->channelBar(), &ChannelBar::infoClicked, this, [this] {
        setProfileShown(ui_->chatPage()->sidePanel() != profile_);
    });

    refreshRequests();
}

// --- New message ------------------------------------------------------------------------------

NewMessageDialog* PlexusUiController::newMessageDialog() const {
    return dialog_.data();
}

void PlexusUiController::openNewMessage() {
    if (dialog_) return;

    // The linked servers that carry DMs, by their aliases here.
    QStringList aliases;
    for (const network::PlexusPeersStore::Server& s : network::PlexusPeersStore::instance().linked())
        if (s.dm && !s.alias.isEmpty()) aliases << s.alias;
    aliases.sort();

    auto* dialog = new NewMessageDialog(homeName(), aliases, network::PlexusPeersStore::instance().fetched());
    dialog_ = dialog;
    dialog->setLinkCheck([this](const QString& link) { return firstContact_->notLinkedLabel(link); });
    connect(dialog, &NewMessageDialog::writeRemote, sessions_, &DmSessionController::lookupRemote);
    connect(dialog, &NewMessageDialog::openLink, this, &PlexusUiController::contactLinkOpened);
    connect(dialog, &NewMessageDialog::writeLocal, this, [this](const QString& name) {
        const QString userId = userIdOf(name);
        if (userId.isEmpty() || userId == QString::number(session_->user().userId())) {
            emit localNameUnknown(name);
            return;
        }
        emit ui_->requestStartDm(userId, name);
    });

    ui::OverlayOptions options;
    options.heading = false;
    ui::Overlay::open(dialog, ui_->chatPage()->window(), options);
}

QString PlexusUiController::userIdOf(const QString& username) const {
    if (!members_) return {};
    QString loose;
    const model::Roster& roster = members_->members();
    for (auto it = roster.constBegin(); it != roster.constEnd(); ++it) {
        if (it->username == username) return QString::number(it.key());
        if (loose.isEmpty() && it->username.compare(username, Qt::CaseInsensitive) == 0) loose = QString::number(it.key());
    }
    return loose;
}

// --- Requests ---------------------------------------------------------------------------------

void PlexusUiController::openRequests() {
    ChatPage* page = ui_->chatPage();
    auto* form = page->form();

    // Neither a channel nor a conversation is the open one: their lists show none chosen.
    {
        const QSignalBlocker hold(form->channelTree->selectionModel());
        form->channelTree->selectionModel()->clearCurrentIndex();
    }
    form->channelTree->clearSelection();
    form->channelTree->viewport()->update();
    {
        const QSignalBlocker hold(form->dmConversationsView->selectionModel());
        form->dmConversationsView->selectionModel()->clearCurrentIndex();
    }
    form->dmConversationsView->clearSelection();

    session_->setCurrentChannelId(0);
    session_->setCurrentDmPeerId(QString());
    session_->setCurrentNotebookId(QString());
    session_->setMyCalendarOpen(false);
    if (leavePlace_) leavePlace_();
    page->showRequests();
    refreshRequests();
}

void PlexusUiController::refreshRequests() {
    ChatPage* page = ui_->chatPage();
    const QStringList held = page->form()->dmConversationsView->heldPeers();
    auto& store = network::FirstContactStore::instance();

    QList<plexusui::RequestRow> rows = plexusui::requestRows(
        held, [&store](const QString& peer) { return store.heldFrom(peer); },
        [this](const QString& peer) {
            if (network::peer::isRemote(peer)) return network::PlexusPeersStore::instance().nameOf(peer);
            return members_ ? members_->shownNameOf(peer.toULongLong()) : QString();
        },
        [this](const QString& peer) { return aliasOf(peer); },
        [&store](const QString& peer) { return store.acceptFailed(peer); });

    // A linked server's person's display name and picture (17g-3); their card still says name@alias under it.
    for (plexusui::RequestRow& row : rows) {
        if (!row.remote) continue;
        row.name = nameShown(row.peer);
        row.pictureHash = network::PlexusPeersStore::instance().profileOf(row.peer).avatarHash;
    }
    page->requestsView()->setHome(homeName());
    page->requestsView()->setRows(rows, QDateTime::currentMSecsSinceEpoch());

    // The header while it is open: how many wait, and that nobody is told.
    if (page->isRequestsShown())
        page->channelBar()->setRequests(text("label.requestsTitle"), text("label.requestsNote").arg(rows.size()));
}

// --- The open conversation --------------------------------------------------------------------

void PlexusUiController::refreshConversation() {
    ChatPage* page = ui_->chatPage();
    const QString peer = session_->currentDmPeerId();
    const bool remote = network::peer::isRemote(peer);

    // The Requests view's header, while it is the page.
    if (page->isRequestsShown()) {
        refreshRequests();
        return;
    }

    // A linked server's person: "Carried by …" after the name, and their profile behind the info button.
    page->channelBar()->setCarriedBy(homeName(), remote ? aliasOf(peer) : QString());
    page->channelBar()->setInfoButton(remote);
    if (!remote) {
        if (page->sidePanel() == profile_) page->setSidePanel(nullptr);
        return;
    }
    messages_->showSendStates(peer);

    bool verified = false;
    DmConversationsModel* model = conversations_->model();
    for (int row = 0; row < model->rowCount(); ++row)
        if (model->item(row)->data(DmConversationsModel::PeerUserIdRole).toString() == peer)
            verified = model->item(row)->data(DmConversationsModel::VerifiedRole).toBool();
    profile_->setPerson(nameShown(peer), network::PlexusPeersStore::instance().shownName(peer), aliasOf(peer), homeName(), verified,
                        network::PlexusPeersStore::instance().profileOf(peer).avatarHash);
    profile_->setCallsRelayed(callWay_ && callWay_(peer));
    profile_->setActions(plexusui::copyLinkOffered(true, network::peer::isUnanswered(peer), verified),
                         plexusui::blockButton(true, network::BlockedUsers::instance().contains(peer)) == plexusui::BlockButton::Unblock,
                         sessions_->outgoingRequestHere(peer));
    page->channelBar()->infoButton()->setChecked(page->sidePanel() == profile_);
}

void PlexusUiController::callWayChanged() {
    QMetaObject::invokeMethod(this, &PlexusUiController::refreshConversation, Qt::QueuedConnection);
}

void PlexusUiController::setProfileShown(bool shown) {
    ChatPage* page = ui_->chatPage();
    const bool remote = network::peer::isRemote(session_->currentDmPeerId());
    page->setSidePanel(shown && remote ? profile_ : nullptr);
    page->channelBar()->infoButton()->setChecked(shown && remote);
    if (shown && remote) refreshConversation();
}

void PlexusUiController::refreshLinks() {
    ChatPage* page = ui_->chatPage();
    page->form()->dmConversationsView->viewport()->update();
    ui_->getMessageModel()->refreshSendStates();
    refreshRequests();
    refreshConversation();
}

void PlexusUiController::waitLater(qint64 sentMs) const {
    if (!waitShown_ || sentMs <= 0) return;
    const qint64 left = std::clamp<qint64>(plexusui::kWaitShownMs - (QDateTime::currentMSecsSinceEpoch() - sentMs), 0, plexusui::kWaitShownMs) + 20;
    if (!waitShown_->isActive() || waitShown_->remainingTime() > left) waitShown_->start(int(left));
}

void PlexusUiController::picturesStored() {
    // Many pictures land together: one repaint for them.
    if (repaintSoon_) repaintSoon_->start();
}

void PlexusUiController::repaintPictures() {
    // Pictures just stored are decoded on the next paint, then drawn again on AvatarCache::avatarReady: every place a
    // linked server's person's picture or a server's badge shows (repainting asks nothing, so no decode loop).
    ChatPage* page = ui_->chatPage();
    page->form()->dmConversationsView->viewport()->update();
    page->form()->listMessages->viewport()->update();
    page->channelBar()->update();
    const auto repaintAll = [](QWidget* root) {
        if (!root) return;
        root->update();
        for (QWidget* child : root->findChildren<QWidget*>()) child->update();
    };
    repaintAll(page->requestsView());
    repaintAll(page->messagesList());
    repaintAll(profile_);
    repaintAll(dialog_.data());
}

QString PlexusUiController::nameShown(const QString& peer) {
    const network::PlexusPeersStore& store = network::PlexusPeersStore::instance();
    const QString display = store.profileOf(peer).displayName;
    if (!display.isEmpty()) return display;
    const QString name = store.nameOf(peer);
    return name.isEmpty() ? QLatin1Char('#') + network::peer::userIdOf(peer) : name;
}

QString PlexusUiController::pictureHashOf(const QString& peer) {
    return network::PlexusPeersStore::instance().profileOf(peer).avatarHash;
}

bool PlexusUiController::linkUp(const QString& peer) const {
    const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peer));
    return server && server->linked && server->up;
}

QString PlexusUiController::aliasOf(const QString& peer) const {
    const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peer));
    return server ? server->alias : QString();
}

QString PlexusUiController::homeName() const {
    const QString name = homeName_ ? homeName_() : QString();
    return name.isEmpty() ? text("label.thisServer") : name;
}

}
