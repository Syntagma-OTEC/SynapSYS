#include "DmConversationController.h"
#include "src/controllers/dm/PlexusPeople.h"

#include <QGuiApplication>
#include <QScrollBar>
#include <QTimer>
#include "src/network/DmUnreadStore.h"
#include "src/network/PeerRef.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/network/PlexusPeersStore.h"
#include "src/network/BlockedUsers.h"
#include "src/ui/components/elements/ModerationNotice/ModerationNotice.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QStandardItem>

#include "src/session/ClientSession.h"
#include "src/controllers/MessageController.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/pages/ChatPage.h"
#include "src/controllers/UiController.h"
#include "src/network/DmSessionStore.h"
#include "src/controllers/dm/DmConversations.h"
#include "src/network/DmHistoryStore.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/delegates/UiMessageDelegate.h"
#include "src/model/Message.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/DmTranscriptWriter.h"
#include "src/utils/MessageMarkup.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/ui/pages/OverlayMessages.h"
#include "ui_chatPage.h"

#include <QFile>
#include <QFileDialog>
#include <QStandardPaths>
#include <algorithm>

using synapsys::model::Message;
using synapsys::network::DmSessionStore;
using synapsys::network::DmHistoryStore;
using synapsys::network::DmUnreadStore;

namespace synapsys::controller {

DmConversationController::DmConversationController(
    session::ClientSession* session,
    MessageController*      messageController,
    UiController*           uiController,
    Ui::ChatPage*         ui,
    QObject*                parent
)
    : QObject(parent),
      session_(session),
      messageController_(messageController),
      uiController_(uiController),
      ui_(ui),
      model_(new DmConversationsModel(this))
{
    Q_ASSERT(session_);
    Q_ASSERT(messageController_);
    Q_ASSERT(uiController_);
    Q_ASSERT(ui_);

    ui_->dmConversationsView->setConversationsModel(model_);

    unreadSaveTimer_ = new QTimer(this);
    unreadSaveTimer_->setSingleShot(true);
    connect(unreadSaveTimer_, &QTimer::timeout, this, [this] {
        if (unreadLoaded_) DmUnreadStore::save(session_->dmAccountId(), session_->dmMasterKey(), unread_, unreadExtra_);
    });

    // A block made or lifted, here or on another device, or a refusal that says the peer blocked
    // this account: the open conversation's composer says so at once.
    using synapsys::network::BlockedUsers;
    const auto refreshFor = [this](const QString& userId) {
        const QString peer = session_->currentDmPeerId();
        if (!peer.isEmpty() && (userId.isEmpty() || userId == peer)) refreshDmComposerState();
    };
    connect(&BlockedUsers::instance(), &BlockedUsers::changed, this, refreshFor);
    connect(&BlockedUsers::instance(), &BlockedUsers::blockedByChanged, this, refreshFor);

    // Only the newest rows of a long history are shown; the rest come in on scroll-up.
    connect(ui_->listMessages->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value == ui_->listMessages->verticalScrollBar()->minimum()) showOlderRows();
    });

    // Queued: the rows are removed once the insertion that grew the list is through.
    connect(uiController_->getMessageModel(), &QAbstractItemModel::rowsInserted, this, [this] { trimShownRows(); },
            Qt::QueuedConnection);
}

void DmConversationController::showOlderRows() {
    const QString peer = session_->currentDmPeerId();
    if (peer.isEmpty() || session_->dmAccountId().isEmpty()) return;

    UiMessageModel* messages = uiController_->getMessageModel();
    const QString oldest = messages->oldestMessageId();
    if (oldest.isEmpty()) return;

    // Lines (events, notices) above the oldest message are shown already; the saved
    // records before the message are the same ones, and are not brought in twice.
    int linesAbove = 0;
    while (linesAbove < messages->rowCount()
           && messages->index(linesAbove, 0).data(UiMessageModel::MessageIdRole).toString() != oldest)
        ++linesAbove;

    const QList<Message> saved = timelineFor(peer, false);
    qsizetype anchor = -1;
    for (qsizetype i = 0; i < saved.size(); ++i) {
        if (saved.at(i).id() != oldest) continue;
        anchor = i;
        break;
    }

    // Not among the saved ones (held for this session only): nothing older to show.
    anchor -= linesAbove;
    if (anchor <= 0) return;

    // As far back as the history goes: the view is trimmed again once it follows the newest.
    const qsizetype take = std::min<qsizetype>(anchor, kOlderPageRows);
    messages->prependMessages(saved.mid(anchor - take, take));
}

void DmConversationController::trimShownRows() {
    if (session_->currentDmPeerId().isEmpty()) return;

    UiMessageModel* messages = uiController_->getMessageModel();
    if (messages->rowCount() <= MessageController::kMaxLoadedRows || !ui_->listMessages->followsNewest()) return;

    messages->trimToNewest(MessageController::kTrimmedRows);
}

void DmConversationController::ensureUnreadLoaded() {
    if (unreadLoaded_ || session_->dmAccountId().isEmpty() || session_->dmMasterKey().isEmpty()) return;

    unread_ = DmUnreadStore::load(session_->dmAccountId(), session_->dmMasterKey());
    unreadExtra_ = DmUnreadStore::loadExtra(session_->dmAccountId(), session_->dmMasterKey());
    unreadLoaded_ = true;
}

void DmConversationController::syncUnread(const QString& peerUserId) {
    ensureUnreadLoaded();
    if (!unreadLoaded_) return;

    const int count = model_->unreadCount(peerUserId);
    if (unread_.value(peerUserId) == count) return;

    if (count > 0) unread_.insert(peerUserId, count);
    else           unread_.remove(peerUserId);
    unreadSaveTimer_->start(1000);
}

bool DmConversationController::ensureRow(const QString& peerUserId) {
    if (model_->hasConversation(peerUserId)) return true;
    const QString own = QString::number(session_->user().userId());
    if (!dmconv::exists(session_->dmAccountId(), peerUserId, own)) return false;

    bool readable = true;
    const bool ephemeral = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), &readable).ephemeral();
    if (!readable) return false;

    // A request to a linked server's person still outstanding (here, or on another device of one's own): a request.
    const bool pending = network::peer::isRemote(peerUserId)
                         && network::DmSessionStore::pendingFirstExists(session_->dmAccountId(), peerUserId);
    onConversationUpsertRequested(peerUserId, shownNameForUserId(peerUserId),
                                  pending ? DmConversationsModel::SessionState::Pending : DmConversationsModel::SessionState::Active,
                                  ephemeral);
    return true;
}

void DmConversationController::resetUnreadState() {
    if (unreadLoaded_ && unreadSaveTimer_->isActive()) {
        unreadSaveTimer_->stop();
        DmUnreadStore::save(session_->dmAccountId(), session_->dmMasterKey(), unread_, unreadExtra_);
    }

    unread_.clear();
    unreadExtra_ = {};
    latest_.clear();
    unreadLoaded_ = false;
    closed_.clear();
}

void DmConversationController::connectSignals() {
    connect(ui_->dmConversationsView, &DmConversationsView::deleteHistoryRequested,
        this, &DmConversationController::onDeleteHistoryRequested);
    connect(ui_->dmConversationsView, &DmConversationsView::exportRequested,
        this, &DmConversationController::onExportRequested);
    connect(uiController_->getUsersTreeModel(), &UsersTreeModel::treeRebuilt,
        this, &DmConversationController::onUsersRosterChanged);
    // People on linked servers are named by their servers (fromName, lookups) and the aliases here (17g-2).
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::namesChanged,
        this, &DmConversationController::onUsersRosterChanged);
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged,
        this, &DmConversationController::onUsersRosterChanged);
    // A change to some members touches only the conversations with them.
    connect(uiController_->getUsersTreeModel(), &UsersTreeModel::membersChanged, this, [this](const QSet<quint64>& ids) {
        bool any = false;
        for (const QString& peer : model_->peers()) {
            if (network::peer::isRemote(peer) || !ids.contains(peer.toULongLong())) continue;
            model_->setPeerName(peer, usernameForUserId(peer));
            refreshPeerProfile(peer);
            any = true;
        }
        if (any) refreshDmComposerState();
    });

    // A conversation left open behind another window piles up a count; coming
    // back to it is reading it.
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive && !session_->currentDmPeerId().isEmpty()) {
            const QString peer = session_->currentDmPeerId();
            model_->clearUnread(peer);
            syncUnread(peer);
            unreadExtra_.unreadTs.remove(peer);
            if (latest_.contains(peer)) setReadPosition(peer, latest_.value(peer));
        }
    });
}

QString DmConversationController::usernameForUserId(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    const QString name = uiController_->getUsersTreeModel()->usernameOf(userId.toULongLong());
    return name.isEmpty() ? userId : name;
}

QString DmConversationController::shownNameForUserId(const QString& userId) const {
    // Someone on a linked server: "name@alias" as their server last told it (17g-2).
    if (network::peer::isRemote(userId)) return network::PlexusPeersStore::instance().shownName(userId);
    // For what is only shown: lists, the bar above a conversation, its events.
    // Questions about who someone is name them by username, which nobody else can wear.
    const QString shown = uiController_->getUsersTreeModel()->shownNameOf(userId.toULongLong());
    return shown.isEmpty() ? usernameForUserId(userId) : shown;
}

DmConversationController::PeerPresence DmConversationController::presenceForUserId(const QString& userId) const {
    PeerPresence result;
    const synapsys::model::Roster& members = uiController_->getUsersTreeModel()->members();
    const auto it = members.constFind(userId.toULongLong());
    if (it == members.constEnd() || it->username.isEmpty()) return result;

    result.found = true;
    result.online = UsersTreeModel::isPresent(UsersTreeModel::statusOf(*it));
    result.mailboxEnabled = it->mailboxOn;
    return result;
}

QList<Message> DmConversationController::timelineFor(const QString& peerUserId, bool includeHeld) const {
    using Event = DmMessageController::Event;
    const QString ownUserId = QString::number(session_->user().userId());
    const QString peerName = usernameForUserId(peerUserId);

    // In the order it reached this device, as it was shown when it came. The
    // file is written in that order; the sender's clock, which each
    // message carries, can be off by any amount, and sorting by it put a
    // message from a fast or slow machine in the wrong place on reload.
    // What was held in memory, never written, goes in by when it came; the
    // saved records get the latest arrival so far as theirs, so they keep
    // their file order whatever this device's clock did meanwhile.
    QList<Message> timeline;
    bool endsWithHistoryOff = false;
    qint64 arrived = 0;
    try {
        for (const auto& m : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey())) {
            const QDateTime when = QDateTime::fromMSecsSinceEpoch(m.timestampMs);
            arrived = std::max(arrived, m.arrivedAtMs);

            if (!m.event.isEmpty()) {
                const Event event = DmMessageController::eventFromName(m.event);
                const bool byMe = m.fromUserId == ownUserId;
                Message divider = DmMessageController::divider(
                    event == Event::Call ? DmMessageController::callLineText(m.plaintext, byMe, peerName)
                    : event == Event::ServerKeyChanged ? DmMessageController::eventText(event, byMe, m.plaintext)
                                         : DmMessageController::eventText(event, byMe, peerName), when
                );
                if (event == Event::Pinned) divider.setKind(QStringLiteral("pin"), m.plaintext);
                if (event == Event::Call) divider.setKind(QStringLiteral("call"), m.plaintext);
                if (const QString change = DmMessageController::deviceChangeOf(event); !change.isEmpty())
                    divider.setKind(QStringLiteral("device"), change);
                divider.setArrivedAtMs(arrived);
                timeline.push_back(divider);
                endsWithHistoryOff = event == Event::HistoryOff;
                continue;
            }

            const bool outgoing = (m.fromUserId == ownUserId);
            Message msg(outgoing ? session_->user().username() : peerName, m.plaintext, when);
            msg.setId(m.id);
            msg.setUserId(outgoing ? session_->user().userId() : network::peer::numericId(peerUserId));
            if (m.edited) msg.setEdited(true);
            if (m.pinnedAtMs != 0) msg.setPinned(QDateTime::fromMSecsSinceEpoch(m.pinnedAtMs), network::peer::numericId(m.pinnedBy));
            msg.setReactions(m.reactions);
            msg.setArrivedAtMs(arrived);
            timeline.push_back(msg);
            endsWithHistoryOff = false;
        }
    } catch (const std::exception& e) {
        qWarning() << "Failed to load DM history with" << peerUserId << ":" << e.what();
    }

    // Stable, and the saved records first: on a tie they stay ahead of what was held.
    const auto byArrival = [](const Message& a, const Message& b) { return a.arrivedAtMs() < b.arrivedAtMs(); };
    if (!includeHeld) return timeline;

    const QList<Message> held = session_->ephemeralMessages(peerUserId);
    timeline += held;

    // A conversation that is ephemeral now says so, unless its history already
    // ends where history was switched off, or this session has said so.
    bool ephemeral = false;
    if (dmconv::exists(session_->dmAccountId(), peerUserId, ownUserId)) {
        ephemeral = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey()).ephemeral();
    } else if (session_->hasPendingOutgoingDmMode(peerUserId)) {
        ephemeral = session_->pendingOutgoingDmMode(peerUserId);
    }
    if (ephemeral && held.isEmpty() && !endsWithHistoryOff) {
        Message notice = DmMessageController::divider(
            DmMessageController::eventText(Event::SessionEphemeral, false, peerName), QDateTime::currentDateTime()
        );
        notice.setArrivedAtMs(std::max(arrived, QDateTime::currentMSecsSinceEpoch()));
        session_->appendEphemeralMessage(peerUserId, notice);
        timeline.push_back(notice);
    }

    std::stable_sort(timeline.begin(), timeline.end(), byArrival);
    return timeline;
}

void DmConversationController::switchToDmConversation(const QString& peerUserId) {
    if (peerUserId.isEmpty() || peerUserId == session_->currentDmPeerId()) return;

    dynamic_cast<UiMessageDelegate*>(ui_->listMessages->itemDelegate())->setDmContext(true);

    // A conversation is not a channel, and has no welcome.
    ui_->listMessages->setChannelName(QString());
    uiController_->chatPage()->channelBar()->setConversation(shownNameForUserId(peerUserId));
    uiController_->chatPage()->clearComposerNotice();
    uiController_->chatPage()->showMessages();

    // Nor as the tree's current row: clicked again, the channel open before must count as a change and open.
    // Quietly, since a change of row is what opens a channel and ends a conversation.
    {
        const QSignalBlocker hold(ui_->channelTree->selectionModel());
        ui_->channelTree->selectionModel()->clearCurrentIndex();
    }
    ui_->channelTree->clearSelection();
    ui_->channelTree->viewport()->update();

    session_->setCurrentChannelId(0);
    session_->setCurrentDmPeerId(peerUserId);
    messageController_->setCurrentChannelId(QString());

    // Opened from the users list, a stored conversation may have no row yet.
    ensureRow(peerUserId);
    for (int i = 0; i < model_->rowCount(); ++i) {
        if (model_->item(i)->data(DmConversationsModel::PeerUserIdRole).toString() != peerUserId) continue;
        ui_->dmConversationsView->setCurrentIndex(model_->index(i, 0));
        break;
    }

    const int waiting = model_->unreadCount(peerUserId);
    model_->clearUnread(peerUserId);
    syncUnread(peerUserId);

    UiMessageModel* messages = uiController_->getMessageModel();
    messages->clear();
    messages->setRepliesResolveLocally(true);

    refreshDmComposerState();

    // What is stored and what this session holds, in the order it happened.
    const QList<Message> timeline = timelineFor(peerUserId);

    // Opened is read: up to the peer's newest message, on every device (never an own one's own-clock time).
    unreadExtra_.unreadTs.remove(peerUserId);
    for (qsizetype i = timeline.size() - 1; i >= 0; --i) {
        const Message& m = timeline.at(i);
        if (!DmUnreadStore::isPositionCandidate(peerUserId, QString::number(m.userId()), m.id())) continue;
        setReadPosition(peerUserId, { m.timestamp().toMSecsSinceEpoch(), m.id() });
        break;
    }

    // The line above the oldest of the messages that were waiting, counted from the newest.
    QString lineId;
    qsizetype lineRow = -1;
    int left = waiting;
    for (qsizetype i = timeline.size() - 1; i >= 0 && waiting > 0; --i) {
        const Message& m = timeline.at(i);
        if (m.id().startsWith(QStringLiteral("divider-")) || QString::number(m.userId()) != peerUserId) continue;
        if (--left == 0) { lineId = m.id(); lineRow = i; break; }
    }

    // Only the newest rows are shown, as in a channel: a history of tens of thousands, laid
    // out whole, would make every new message a pass over all of them. The line's own row
    // is shown too, up to what the view keeps cached; older rows come in on scroll-up.
    qsizetype first = std::max<qsizetype>(0, timeline.size() - MessageController::kMaxLoadedRows);
    if (lineRow >= 0 && lineRow < first) first = std::max<qsizetype>(lineRow, timeline.size() - kMostShownRows);
    messages->setMessages(first > 0 ? timeline.mid(first) : timeline);

    if (!lineId.isEmpty() && lineRow >= first) messages->setNewMessagesLine(lineId);
}

QHash<QString, DmConversationController::ReadPosition> DmConversationController::readPositions() {
    ensureUnreadLoaded();
    return unreadExtra_.positions;
}

void DmConversationController::setReadPosition(const QString& peerUserId, const ReadPosition& position) {
    ensureUnreadLoaded();
    if (!unreadLoaded_ || peerUserId.isEmpty() || position.ts <= 0 || position.id.isEmpty()) return;

    const auto held = unreadExtra_.positions.constFind(peerUserId);
    if (held != unreadExtra_.positions.constEnd() && (held->ts > position.ts || (held->ts == position.ts && held->id == position.id)))
        return;
    unreadExtra_.positions.insert(peerUserId, position);
    unreadSaveTimer_->start(1000);
    emit readPositionChanged(peerUserId);
}

void DmConversationController::onMessageArrived(const QString& peerUserId, const QString& messageId, qint64 timestampMs,
                                                bool seen) {
    if (peerUserId.isEmpty() || messageId.isEmpty() || timestampMs <= 0) return;
    ensureUnreadLoaded();
    if (!latest_.contains(peerUserId) || latest_.value(peerUserId).ts <= timestampMs) latest_.insert(peerUserId, { timestampMs, messageId });

    // Seen: read up to it. Not seen: when it was sent, so another device's position can clear it.
    if (seen) {
        setReadPosition(peerUserId, { timestampMs, messageId });
        return;
    }
    QList<qint64>& stamps = unreadExtra_.unreadTs[peerUserId];
    stamps.append(timestampMs);
    std::sort(stamps.begin(), stamps.end());
    while (stamps.size() > DmUnreadStore::kMaxUnreadTs) stamps.removeFirst();
    unreadSaveTimer_->start(1000);
}

bool DmConversationController::applySyncedReadPosition(const QString& peerUserId, const ReadPosition& position) {
    ensureUnreadLoaded();
    if (!unreadLoaded_ || peerUserId.isEmpty() || position.ts <= 0 || position.id.isEmpty()) return false;

    // Never back: a position behind the one held stays the held one's.
    const auto held = unreadExtra_.positions.constFind(peerUserId);
    if (held != unreadExtra_.positions.constEnd() && held->ts > position.ts) return false;
    unreadExtra_.positions.insert(peerUserId, position);
    unreadSaveTimer_->start(1000);
    ensureRow(peerUserId);

    // What waits and was sent no later than it is read.
    const int count = model_->unreadCount(peerUserId);
    if (count <= 0) return true;
    const int left = DmUnreadStore::readUpTo(unreadExtra_, peerUserId, count, position.ts,
                                             latest_.contains(peerUserId) ? latest_.value(peerUserId).ts : 0);
    if (left >= count) return true;
    if (left == 0) model_->clearUnread(peerUserId);
    else model_->setUnreadCount(peerUserId, left);
    syncUnread(peerUserId);
    return true;
}

void DmConversationController::reloadShownHistory(const QString& peerUserId) {
    ensureRow(peerUserId);
    if (peerUserId.isEmpty() || peerUserId != session_->currentDmPeerId()) return;

    // The newest rows again, as opening it shows them; what the view had scrolled to goes.
    const QList<Message> timeline = timelineFor(peerUserId);
    const qsizetype first = std::max<qsizetype>(0, timeline.size() - MessageController::kMaxLoadedRows);
    uiController_->getMessageModel()->setMessages(first > 0 ? timeline.mid(first) : timeline);
}

void DmConversationController::refreshDmComposerState() {
    if (session_->currentDmPeerId().isEmpty()) return;

    // A block either way closes the composer, and says which. The server refuses the messages
    // in any case; this only says so before one is written.
    using synapsys::network::BlockedUsers;
    using synapsys::ui::ModerationTone;
    const QString peer = session_->currentDmPeerId();
    ChatPage* page = uiController_->chatPage();

    // Files to someone on a linked server only while their server takes them and the conversation is open both ways
    // (17g-3, ComposerController's rule); else the "+" is hidden.
    // "Files up to N MB" on the composer's right for them while files are possible (17g-3b, board PlexusDM).
    if (auto* edit = qobject_cast<DynQTextEdit*>(ui_->inputMessage)) {
        edit->setAttachmentsEnabled(!network::peer::isRemote(peer) || (attachmentsAllowed_ && attachmentsAllowed_(peer)));
        const int mb = plexuspeople::capLineMb(fileCap_ ? fileCap_(peer) : 0, network::peer::isRemote(peer) && !closed_.contains(peer));
        edit->setCapLine(mb > 0 ? QCoreApplication::translate("DmConversationController", "label.filesUpTo").arg(mb) : QString());
    }

    // Closed by the home server (17g-3): the line in the conversation says why and what to do.
    if (closed_.contains(peer)) {
        page->clearComposerNotice();
        ui_->inputMessage->setEnabled(false);
        ui_->inputMessage->setPlaceholderText(
            QCoreApplication::translate("DmConversationController", "placeholder.messageClosed"));
        return;
    }

    if (BlockedUsers::instance().contains(peer)) {
        wireBlockNotice();
        page->setComposerNotice(ModerationTone::Blocking,
            QCoreApplication::translate("DmConversationController", "label.youBlockedPeer").arg(shownNameForUserId(peer)),
            QCoreApplication::translate("DmConversationController", "button.unblock"));
        return;
    }
    if (BlockedUsers::instance().blockedBy(peer)) {
        page->setComposerNotice(ModerationTone::BlockedBy,
            QCoreApplication::translate("DmConversationController", "label.peerBlockedYou"));
        return;
    }
    page->clearComposerNotice();

    bool sessionExists = dmconv::exists(session_->dmAccountId(), session_->currentDmPeerId(),
                                        QString::number(session_->user().userId()));

    // A request to a linked server's person whose first message went (or, for an address nobody was found at, was
    // kept here): nothing more until they accept, the same either way (17g-2b).
    const bool remote = network::peer::isRemote(peer);
    if (remote && requestOutstanding_ && requestOutstanding_(peer)) sessionExists = false;
    if (!sessionExists) {
        ui_->inputMessage->setEnabled(false);
        ui_->inputMessage->setPlaceholderText(
            QCoreApplication::translate("AppController", "placeholder.messageInput.pendingRequest")
        );
        return;
    }

    PeerPresence presence = presenceForUserId(session_->currentDmPeerId());
    if (presence.found && !presence.online && !presence.mailboxEnabled) {
        ui_->inputMessage->setEnabled(false);
        ui_->inputMessage->setPlaceholderText(
            QCoreApplication::translate("DmConversationController", "placeholder.messageInput.peerOffline"));
        return;
    }

    ui_->inputMessage->setEnabled(true);
    // To a linked server's person: "Message name@alias" (17g-2b, board PlexusDM). One call: a name holding "%2" stays one.
    ui_->inputMessage->setPlaceholderText(remote
        ? QCoreApplication::translate("DmConversationController", "placeholder.messageRemote").arg(shownNameForUserId(peer))
        : QCoreApplication::translate("AppController", "placeholder.messageInput.text"));
}

void DmConversationController::wireBlockNotice() {
    if (blockNoticeWired_) return;
    blockNoticeWired_ = true;

    // Unblock, from the notice: for whoever the open conversation is with when it is clicked.
    connect(uiController_->chatPage()->composerNotice(), &synapsys::ui::ComposerNotice::actionClicked, this, [this] {
        // A linked server's person too (17g-3): by their store key.
        const QString peer = session_->currentDmPeerId();
        if (!peer.isEmpty() && synapsys::network::BlockedUsers::instance().contains(peer))
            uiController_->requestBlockChangeKey(peer, false);
    });
}

void DmConversationController::markClosed(const QString& peerUserId) {
    if (peerUserId.isEmpty() || closed_.contains(peerUserId)) return;

    closed_.insert(peerUserId);
    if (peerUserId == session_->currentDmPeerId()) refreshDmComposerState();
}

void DmConversationController::onConversationUpsertRequested(const QString& peerUserId, const QString& displayName,
                                                               DmConversationsModel::SessionState state, bool ephemeral) {
    // A new request or session with someone the home server closed opens it again: its kept row takes the new
    // state (a request is Pending again, not the old Active) and the composer opens.
    const bool reopened = closed_.remove(peerUserId) > 0;
    const bool isNew = !model_->hasConversation(peerUserId);
    model_->upsertConversation(peerUserId, displayName, state, ephemeral);
    if (isNew) refreshPeerProfile(peerUserId);
    if (reopened && !isNew) {
        model_->setSessionState(peerUserId, state);
        if (peerUserId == session_->currentDmPeerId()) refreshDmComposerState();
    }

    ensureUnreadLoaded();
    if (isNew && unread_.value(peerUserId) > 0)
        model_->setUnreadCount(peerUserId, unread_.value(peerUserId));
}

void DmConversationController::onConversationSessionStateChanged(const QString& peerUserId, DmConversationsModel::SessionState state) {
    model_->setSessionState(peerUserId, state);
}

void DmConversationController::onConversationVerifiedChanged(const QString& peerUserId, bool verified) {
    model_->setVerified(peerUserId, verified);
}
    
void DmConversationController::onConversationRemoved(const QString& peerUserId) {
    closed_.remove(peerUserId);
    model_->removeConversation(peerUserId);
    if (unread_.remove(peerUserId) > 0) unreadSaveTimer_->start(1000);
    session_->clearEphemeralMessages(peerUserId);
    session_->clearPendingOutgoingDmMode(peerUserId);

    if (peerUserId == session_->currentDmPeerId()) {
        session_->setCurrentDmPeerId(QString());
        emit needsChannelFallback();
    }
}

void DmConversationController::onConversationDismissed(const QString& peerUserId) {
    model_->removeConversation(peerUserId);
    if (unread_.remove(peerUserId) > 0) unreadSaveTimer_->start(1000);
    session_->clearEphemeralMessages(peerUserId);
    session_->clearPendingOutgoingDmMode(peerUserId);

    if (peerUserId == session_->currentDmPeerId()) {
        session_->setCurrentDmPeerId(QString());
        uiController_->getMessageModel()->clear();
        ui_->inputMessage->setEnabled(false);
    }
}

void DmConversationController::onDmSessionEstablished(const QString& peerUserId, bool ephemeral) {
    // Said where the session starts, and kept with what this session holds,
    // so it is still there when the conversation is opened again.
    if (ephemeral) {
        const Message notice = DmMessageController::divider(
            DmMessageController::eventText(DmMessageController::Event::SessionEphemeral, false, shownNameForUserId(peerUserId)),
            QDateTime::currentDateTime());
        session_->appendEphemeralMessage(peerUserId, notice);
        if (peerUserId == session_->currentDmPeerId()) uiController_->getMessageModel()->addMessage(notice);
    }

    if (peerUserId != session_->currentDmPeerId()) return;

    // Both the requester's and the responder's acceptance paths land here.
    ui_->inputMessage->setEnabled(true);
    ui_->inputMessage->setPlaceholderText(
        QCoreApplication::translate("AppController", "placeholder.messageInput.text"));
}

void DmConversationController::onLastMessagePreviewChanged(const QString& peerUserId, const QString& preview, bool markUnread) {
    // A message in a stored conversation with no row, from the mailbox at
    // login for one, has to show up somewhere.
    ensureRow(peerUserId);
    model_->setLastMessagePreview(peerUserId, preview, markUnread);
    syncUnread(peerUserId);
}

void DmConversationController::onComposerRefreshNeeded(const QString& peerUserId) {
    if (peerUserId != session_->currentDmPeerId()) return;
    refreshDmComposerState();
}

void DmConversationController::onDeleteHistoryRequested(const QString& peerUserId) {
    if (peerUserId.isEmpty()) return;

    // Its images and files first: they are only reachable through the history's text.
    try {
        QVector<utils::MessageMarkup::Attachment> images;
        QVector<utils::MessageMarkup::FileAttachment> files;
        for (const auto& record : DmHistoryStore::load(session_->dmAccountId(), peerUserId, session_->dmMasterKey())) {
            images += utils::MessageMarkup::attachments(record.plaintext);
            files += utils::MessageMarkup::files(record.plaintext);
        }

        utils::AttachmentImages::instance().forget(images);
        utils::AttachmentFiles::instance().forget(files);
    } catch (const std::exception& e) {
        qWarning() << "Could not read the history of" << peerUserId << "to remove its images:" << e.what();
    }

    DmHistoryStore::remove(session_->dmAccountId(), peerUserId);
    session_->clearEphemeralMessages(peerUserId);

    if (peerUserId == session_->currentDmPeerId()) {
        uiController_->getMessageModel()->clear();
    }
}

void DmConversationController::onHistoryModeChanged(const QString& peerUserId, bool ephemeral) {
    model_->setEphemeral(peerUserId, ephemeral);
    if (peerUserId == session_->currentDmPeerId()) refreshDmComposerState();
}

void DmConversationController::onExportRequested(const QString& peerUserId) {
    if (peerUserId.isEmpty()) return;

    const QString peerName = usernameForUserId(peerUserId);
    auto tr = [](const char* key) { return QCoreApplication::translate("DmConversationController", key); };

    // What is not saved is not exported either: an ephemeral conversation
    // was agreed to leave no copy.
    bool readable = true;
    bool ephemeral = dmconv::state(session_->dmAccountId(), peerUserId, session_->dmMasterKey(), &readable).ephemeral();
    if (!readable) ephemeral = true;

    if (ephemeral) {
        synapsys::ui::showNotice(ui_->dmConversationsView, QMessageBox::Information, tr("messageBox.exportEphemeral.title"),
                                 tr("messageBox.exportEphemeral.body"));
        return;
    }

    // The other person is told, so they have to be reachable.
    const PeerPresence presence = presenceForUserId(peerUserId);
    const bool reachable = dmconv::exists(session_->dmAccountId(), peerUserId, QString::number(session_->user().userId()))
                           && (!presence.found || presence.online || presence.mailboxEnabled);
    if (!reachable) {
        synapsys::ui::showNotice(ui_->dmConversationsView, QMessageBox::Warning, tr("messageBox.exportUnavailable.title"),
                                 tr("messageBox.exportUnavailable.body").arg(peerName));
        return;
    }

    const QString suggested = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)).filePath(
        utils::MessageMarkup::safeFileName(tr("label.exportFileName").arg(peerName, QDate::currentDate().toString(Qt::ISODate))));
    const QString path = QFileDialog::getSaveFileName(ui_->dmConversationsView->window(), tr("dialog.exportConversation.title"),
                                                      suggested, tr("label.exportFileFilter"));
    if (path.isEmpty()) return;

    QVector<utils::DmTranscript::Entry> entries;
    const quint64 me = session_->user().userId();

    // Saved history only: an ephemeral stretch in between stays out of the file.
    for (const Message& m : timelineFor(peerUserId, false)) {
        if (m.deleted()) continue;

        utils::DmTranscript::Entry e;
        e.id      = m.id();
        e.divider = m.id().startsWith(QStringLiteral("divider-"));
        e.mine    = !e.divider && m.userId() == me;
        e.author  = e.divider ? QString() : (e.mine ? session_->user().username() : peerName);
        e.when    = m.timestamp();
        e.text    = m.content();
        e.edited  = m.edited();
        entries.push_back(e);
    }

    utils::DmTranscript::Header header{ peerName, session_->user().username(), QDateTime::currentDateTime() };
    auto* model = uiController_->getMessageModel();
    auto* writer = new utils::DmTranscriptWriter(header, entries, [model](quint64 id) { return model->nameForUserId(id); }, path, this);

    connect(writer, &utils::DmTranscriptWriter::finished, this, [this, peerUserId, peerName, path, tr](bool ok, const QString& error) {
        if (!ok) {
            synapsys::ui::showNotice(ui_->dmConversationsView, QMessageBox::Warning, tr("messageBox.exportFailed.title"),
                                     tr("messageBox.exportFailed.body").arg(path, error));
            return;
        }

        // The other person is always told. Where they cannot be, the file
        // does not stay.
        if (!exportNoticeSender_ || !exportNoticeSender_(peerUserId)) {
            QFile::remove(path);
            synapsys::ui::showNotice(ui_->dmConversationsView, QMessageBox::Warning, tr("messageBox.exportNotTold.title"),
                                     tr("messageBox.exportNotTold.body").arg(peerName));
            return;
        }

        emit conversationExported(peerUserId);
    });

    utils::AttachmentImages::instance().setDmAccount(session_->dmAccountId());
    writer->start();
}

void DmConversationController::onUsersRosterChanged() {
    // Rows restored before the roster arrived were named by id.
    for (const QString& peer : model_->peers()) {
        model_->setPeerName(peer, usernameForUserId(peer));
        refreshPeerProfile(peer);
    }

    refreshDmComposerState();
}

void DmConversationController::refreshPeerProfile(const QString& peerUserId) {
    // Found by id, and the picture read through the model, from the store; a linked server's person has no row here.
    if (network::peer::isRemote(peerUserId)) return;
    const QModelIndex row = uiController_->getUsersTreeModel()->indexOfUser(peerUserId.toULongLong());
    if (!row.isValid()) return;

    model_->setPeerProfile(peerUserId, row.data(UsersTreeModel::AvatarBase64Role).toString(),
                           row.data(UsersTreeModel::StatusRole).toInt(),
                           row.data(UsersTreeModel::CustomStatusRole).toString());
}

} // namespace synapsys::controller