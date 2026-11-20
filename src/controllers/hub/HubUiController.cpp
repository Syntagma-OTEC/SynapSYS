/**
 * @file HubUiController.cpp
 * @brief Implementation of HubUiController.h.
 * @author SashexSRB
 */

#include "HubUiController.h"

#include "src/controllers/sources/ChannelSource.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/PlexusPeople.h"
#include "src/controllers/sources/HubCallSource.h"
#include "src/controllers/sources/HubMemberSource.h"
#include "src/controllers/sources/HubPinSource.h"
#include "src/controllers/sources/HubSearchSource.h"
#include "src/controllers/hub/HubController.h"
#include "src/model/Role.h"
#include "src/network/AttachmentTransfer.h"
#include "src/network/BlockedUsers.h"
#include "src/network/GifFavorites.h"
#include "src/network/GifService.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/shared/SecureProtocol.h"
#include "src/session/ClientSession.h"
#include "src/theme/DisplayPrefs.h"
#include "src/utils/AvatarCache.h"
#include "src/utils/AvatarStore.h"
#include "src/controllers/sources/MemberSource.h"
#include "src/controllers/sources/SearchSource.h"
#include "src/utils/MessageMarkup.h"

#include "src/utils/ExpressionCatalog.h"
#include "src/ui/components/dialogs/HubJoinDialog.h"
#include "src/ui/components/dialogs/ImageViewerDialog.h"
#include "src/ui/components/elements/Attachments/SaveAttachment.h"
#include "src/ui/components/elements/ChannelViews/ChannelBar.h"
#include "src/ui/components/elements/DynQTextEdit/DynQTextEdit.h"
#include "src/ui/components/elements/Friends/FriendMenu.h"
#include "src/ui/components/elements/Hub/HubBanners.h"
#include "src/controllers/UiController.h"
#include "src/ui/components/elements/Markdown/MessageDocument.h"
#include "src/ui/components/elements/MemberCard/MemberCard.h"
#include "src/ui/components/elements/Hub/HubsPage.h"
#include "src/ui/components/elements/Sidebar/SidebarSwitch.h"
#include "src/controllers/sources/HubThreadSource.h"
#include "src/ui/components/elements/Threads/ThreadPanel.h"
#include "src/ui/components/elements/Voice/StreamSide.h"
#include "src/ui/components/models/UiMessageModel.h"
#include "src/ui/components/views/DmConversationsView.h"
#include "src/ui/components/views/UiMessageView.h"
#include "src/ui/pages/ChatPage.h"
#include "src/ui/Avatars.h"
#include "src/ui/Menu.h"
#include "src/ui/PopupArea.h"
#include "src/ui/pages/Overlay.h"
#include "src/ui/components/elements/Plexus/PlexusBadge.h"
#include "src/ui/pages/server/HubDialogs.h"
#include "src/ui/pages/server/PlexusFormat.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/utils/AttachmentFiles.h"
#include "src/utils/AttachmentImages.h"
#include "src/utils/DateTimeFormat.h"
#include "src/utils/MessageMarkup.h"
#include "src/utils/RevealInFolder.h"
#include "ui_chatPage.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QLineEdit>
#include <QSettings>
#include <QStandardPaths>
#include <QLocale>
#include <QRegularExpression>
#include <QScrollBar>
#include <QToolButton>
#include <QTimer>


#include <algorithm>
#include <utility>

namespace synapsys::controller {

using namespace hubwire;

namespace {
    QString text(const char* key) { return QCoreApplication::translate("HubUiController", key); }

    /** @brief The least pause before the open hub's header and side panel are drawn again. */
    constexpr int kPostsPauseMs = 30;

    /** @brief Opens a menu at @p at, inside the window it belongs to: above the point when there is no room under it. */
    void popUpInWindow(QMenu* menu, const QPoint& at) {
        const QRect area = synapsys::ui::popupArea(menu, at);
        const QSize size = menu->sizeHint();
        QPoint pos = at;
        if (pos.y() + size.height() > area.bottom()) pos.setY(std::max(area.top(), at.y() - size.height()));
        if (pos.x() + size.width() > area.right()) pos.setX(std::max(area.left(), area.right() - size.width()));
        menu->popup(pos);
    }

}

HubUiController::HubUiController(HubController* hubs, ChatPage* page, session::ClientSession* session, ui::IUserPrompts* prompts,
                                 QObject* parent)
    : QObject(parent), hubs_(hubs), page_(page), session_(session), prompts_(prompts) {
    // The page and its widgets go before the connection and the controllers when the window closes (quit while connected).
    connect(page, &QObject::destroyed, this, &HubUiController::pageGone);

    // The header and side panel drawn again once for a burst of member changes.
    postsTimer_ = new QTimer(this);
    postsTimer_->setSingleShot(true);
    postsTimer_->setInterval(kPostsPauseMs);
    connect(postsTimer_, &QTimer::timeout, this, &HubUiController::refreshOpen);

    // The members, pins and search the home columns list; what they open comes back here.
    members_ = new HubMemberSource(hubs_, session_, this);
    connect(members_, &HubMemberSource::cardWanted, this, [this](const QString& fp, const QString& userId, const QRect& anchor) {
        showCard(fp, userId, anchor, true);
    });
    connect(members_, &HubMemberSource::menuWanted, this, &HubUiController::openMemberMenu);
    connect(members_, &HubMemberSource::leaveWanted, this, &HubUiController::confirmLeave);
    pinSource_ = new HubPinSource(hubs_, this);
    connect(pinSource_, &HubPinSource::jumpWanted, this, [this](const QString& postId) { jumpTo(postId, QString()); });
    searchSource_ = new HubSearchSource(hubs_, this);
    connect(searchSource_, &HubSearchSource::foundWanted, this, &HubUiController::openFound);
    threadPanel_ = page_->threadPanel();
}

void HubUiController::setTransfer(network::AttachmentTransfer* transfer) {
    if (transfer_ || !transfer) return;
    transfer_ = transfer;
    // A failed post's files going up again (Retry): the new ids into its words, then sent again (review 10: an entry is
    // taken out of reuploads_ before anything that may call back into here).
    connect(transfer_, &network::AttachmentTransfer::uploadHashed, this, [this](const QString& ref, const QString& hash) {
        for (Reupload& r : reuploads_)
            if (r.oldByRef.contains(ref)) r.hashByRef.insert(ref, hash);
    });
    connect(transfer_, &network::AttachmentTransfer::uploadFinished, this, [this](const QString& ref, const QString& attachmentId) {
        QString opId;
        for (auto it = reuploads_.cbegin(); it != reuploads_.cend() && opId.isEmpty(); ++it)
            if (it->oldByRef.contains(ref)) opId = it.key();
        if (opId.isEmpty()) return;
        Reupload r = reuploads_.take(opId);
        const FileRef old = r.oldByRef.take(ref);
        r.done << attachmentId;
        const Hub* h = hubs_->hub(r.hubKey);
        const WaitingOp* op = hubs_->waitingOp(opId);
        const QString fresh = h ? hostFileId(h->hostFp, hubs_->ownFingerprint(), attachmentId) : QString();
        // The same blob, so the same hash; anything else is not the post's file. A post deleted meanwhile: quietly undone.
        if (!h || !op || fresh.isEmpty() || r.hashByRef.value(ref) != old.hash) {
            abandon(r);
            if (h && op && prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubReuploadFailed"));
            return;
        }
        r.newIds.insert(old.id, fresh);
        if (!r.oldByRef.isEmpty()) {
            reuploads_.insert(opId, r);
            return;
        }
        QVector<FileRef> files;
        for (FileRef f : op->files) {
            f.id = r.newIds.value(f.id);
            f.size = 0;
            files.append(f);
        }
        const QString words = utils::MessageMarkup::rewriteAttachmentIds(op->text, [&](const QString& id) { return r.newIds.value(id); });
        hubs_->retryWith(opId, words, files);
    });
    connect(transfer_, &network::AttachmentTransfer::uploadFailed, this, [this](const QString& ref, const QString& error) {
        QString opId;
        for (auto it = reuploads_.cbegin(); it != reuploads_.cend() && opId.isEmpty(); ++it)
            if (it->oldByRef.contains(ref)) opId = it.key();
        if (opId.isEmpty()) return;
        Reupload r = reuploads_.take(opId);
        r.oldByRef.remove(ref);
        abandon(r);
        // Lost with the connection, or the post gone: nothing to say; Retry again does it all again.
        if (error != QLatin1String("DISCONNECTED") && hubs_->waitingOp(opId) && prompts_)
            prompts_->warn(text("messageBox.hubActFailed.title"), HubMessageSource::errorText(error));
    });
}

void HubUiController::abandon(const Reupload& r) {
    // What is still going up stops; what went up is let go on the server.
    for (const QString& other : r.oldByRef.keys()) transfer_->cancelUpload(other);
    for (const QString& id : r.done) transfer_->release(id);
}

HubJoinDialog* HubUiController::joinDialog() const {
    return joinDialog_.data();
}

UiMessageView* HubUiController::list() const {
    return page_->form()->listMessages;
}

DynQTextEdit* HubUiController::composer() const {
    return page_->form()->inputMessage;
}

HubBanners* HubUiController::banners() const {
    return page_->hubBanners();
}

void HubUiController::setMessageLists(UiController* lists, HubMessageSource* messages) {
    if (lists_ || !lists) return;
    lists_ = lists;
    messages_ = messages;
    // Drawn as the channel's lists, with the hub's look and menu; a card or a channel it names opens here.
    messages_->bindRows(lists_->addListModel(list(), messages_->rows(), messages_->menuRules()), false);
    messages_->bindRows(lists_->addListModel(threadPanel_->view(), messages_->threadRows(), messages_->menuRules()), true);
    connect(messages_, &HubMessageSource::cardWanted, this, [this](const QString& fp, const QString& userId, const QRect& anchor) {
        showCard(fp, userId, anchor);
    });
    connect(messages_, &HubMessageSource::channelWanted, this, [this](const QString& channelId) {
        if (hubs_->isOpen()) openChannel(hubs_->openHub(), channelId);
    });
    connect(messages_, &HubMessageSource::linkWanted, this, [this](const QString& href, const QString& words) {
        lists_->openMessageLink(href, words);
    });
    connect(messages_, &HubMessageSource::rowsShown, this, &HubUiController::onRowsShown);
}

void HubUiController::showRows(bool hub) {
    if (!lists_ || !page_) return;
    lists_->showListModel(list(), hub ? messages_->rows() : lists_->getMessageModel());
}

void HubUiController::setComposer(const QString& placeholder, const QString& right, bool warn, bool enabled) {
    DynQTextEdit* edit = composer();
    edit->setPlaceholderText(placeholder);
    edit->setCapLine(right, warn);
    edit->setEnabled(enabled);
}

void HubUiController::connectSignals() {
    connect(hubs_, &HubController::hubsChanged, this, [this] {
        refreshList();
        refreshTab();
        refreshOpen();
        refreshThread();
        if (channelsDialog_)
            if (const Hub* h = hubs_->hub(channelsHub_)) channelsDialog_->setChannels(h->channels);
    });
    connect(hubs_, &HubController::unreadChanged, this, [this] {
        refreshList();
        refreshTab();
    });
    connect(hubs_, &HubController::membersChanged, this, [this](const QString& key) {
        // Ranks of any hub may change who keeps its channels (the Hubs list's Edit channels…).
        refreshList();
        // The hub's servers came: the Move pop-up's list.
        if (moveDialog_ && key == moveHub_) moveDialog_->setTargets(moveTargets(key));
        if (key == hubs_->openHub() && !postsTimer_->isActive()) postsTimer_->start();
    });
    connect(hubs_, &HubController::threadChanged, this, [this] {
        const QString root = hubs_->openThreadRoot();
        if (root.isEmpty()) showThread(false);
        else if (!threadShown()) openThread(root);  // opened from the Threads list
        else refreshThread();
    });
    connect(hubs_, &HubController::pictureStored, this, [this] {
        if (page_->isHubShown()) list()->viewport()->update();
        threadPanel_->view()->viewport()->update();
    });
    connect(hubs_, &HubController::joinFailed, this, [this](const QString&, const QString& error) {
        if (prompts_) prompts_->warn(text("messageBox.hubJoinFailed.title"),
                                     error == QLatin1String("NOT_ALLOWED") ? text("error.hubNotAllowedJoin") : HubMessageSource::errorText(error));
    });
    connect(hubs_, &HubController::actFailed, this, [this](const QString& op, const QString& error) {
        // A channel act the Channels pop-up sent: said there, where it was asked.
        if (op == QLatin1String("channel") && channelsDialog_) {
            channelsDialog_->showError(HubMessageSource::errorText(error));
            return;
        }
        // The owner's move: what the target's or the switch's refusals mean, not a join's or a post's.
        QString why = HubMessageSource::errorText(error);
        if (op == QLatin1String("move") && error == QLatin1String("NOT_LINKED")) why = text("error.hubMoveNotLinked");
        else if (op == QLatin1String("move") && error == QLatin1String("PEER_UNREACHABLE")) why = text("error.hubMoveUnreachable");
        else if (op == QLatin1String("move") && error == QLatin1String("NOT_SUPPORTED")) why = text("error.hubMoveNotSupported");
        else if (op == QLatin1String("movecancel") && error == QLatin1String("NOT_ALLOWED")) why = text("error.hubMoveSwitching");
        else if (op == QLatin1String("movecancel") && error == QLatin1String("NOT_FOUND")) why = text("error.hubMoveNone");
        if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), why);
    });
    connect(hubs_, &HubController::channelAnswered, this, [this](const QString& error) {
        if (channelsDialog_) channelsDialog_->showError(error.isEmpty() ? QString() : HubMessageSource::errorText(error));
    });
    // Taken out of a hub (E4): said in an in-app notice; the list follows on its own.
    connect(hubs_, &HubController::outOfHub, this, [this](const QString& hubName, const QString& reason) {
        if (!prompts_) return;
        // One call: a name holding "%2" stays a name.
        prompts_->info(text("messageBox.hubOut.title"),
                       (reason == QLatin1String("banned") ? text("label.hubBannedFrom")
                        : reason == QLatin1String("moved") ? text("label.hubMovedOut") : text("label.hubRemovedFrom")).arg(hubName));
    });

    connect(page_->hubsPage(), &HubsPage::channelClicked, this, [this](const QString& key, const QString& channelId) {
        openChannel(key, channelId);
    });
    // Hub calls: who is in each, under its row.
    if (calls_) {
        connect(calls_, &HubCallSource::peopleChanged, page_->hubsPage(), [this, list = QPointer<HubsPage>(page_->hubsPage())](const QString& key,
                                                                                                                         const QString& channelId) {
            if (list) list->setCallPeople(key, channelId, calls_->peopleOf(key, channelId));
        });
    }
    connect(page_->hubsPage(), &HubsPage::joinClicked, this, &HubUiController::openJoin);
    connect(page_->hubsPage(), &HubsPage::leaveRequested, this, &HubUiController::confirmLeave);
    connect(page_->hubsPage(), &HubsPage::editChannelsRequested, this, &HubUiController::openChannels);
    // Its owner's move: the pop-up, or the cancel's yes; the move's end re-keys everything held for the hub.
    connect(page_->hubsPage(), &HubsPage::moveRequested, this, &HubUiController::openMove);
    connect(page_->hubsPage(), &HubsPage::cancelMoveRequested, this, &HubUiController::confirmCancelMove);
    connect(hubs_, &HubController::hubMoved, this, &HubUiController::onHubMoved);
    connect(hubs_, &HubController::moveStarted, this, &HubUiController::onMoveStarted);
    connect(banners(), &HubBanners::movedNoticeClosed, this, [this] { movedNotices_.remove(hubs_->openHub()); });
    // A hub's ranks asked for when its menu opens and they are not known yet (it was never opened here).
    connect(page_->hubsPage(), &HubsPage::headerMenuOpened, hubs_, &HubController::fetchRanks);

    // The Search page: a result opens its channel, its thread, the post.

    // Retry of a post with files uploads them again; a host back lets what failed meanwhile load again.
    connect(hubs_, &HubController::reuploadWanted, this, &HubUiController::reupload);
    connect(hubs_, &HubController::hostBack, this, [] {
        utils::AttachmentImages::instance().retryTransient();
        utils::AttachmentFiles::instance().retryTransient();
    });
    // Save As while the host is away: said as that, in-app; the file can be saved once it is back.
    connect(&utils::AttachmentFiles::instance(), &utils::AttachmentFiles::saveWaitsForHost, this, [this] {
        const Hub* h = hubs_->hub(hubs_->openHub());
        if (!prompts_) return;
        // One call: a name holding "%2" stays a name.
        prompts_->warn(text("messageBox.hubSaveWaits.title"), text("label.hubSaveWaits").arg(h ? hubs_->hostName(*h) : QString()));
    });

    // The open thread.
    connect(threadPanel_, &ThreadPanel::closeRequested, this, [this] {
        showThread(false);
    });
    connect(threadPanel_->view()->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value < 60 && hubs_->hasOlderReplies() && !hubs_->repliesLoading() && threadShown()) hubs_->loadOlderReplies();
    });

    // Leaving the hub's page, for a channel, a conversation or anything else: nothing is open there any more.
    // Another place opened over the same list: the hub channel is left.
    connect(session_, &session::ClientSession::placeChanged, this, [this](const model::Place& place) {
        if (page_ && place.isValid() && place.kind != model::PlaceKind::HubChannel) page_->leaveHub();
    });
    connect(page_, &ChatPage::hubShownChanged, this, [this](bool shown) {
        showRows(shown);
        if (shown) return;
        hubs_->close();
        session_->setCurrentHubChannel(QString(), QString());
        if (threadShown()) releaseThreadPanel();
        jumpPost_.clear();
        jumpRoot_.clear();
        for (QWidget* w : { static_cast<QWidget*>(threadPanel_),
                            static_cast<QWidget*>(page_->streamSide()) })
            if (page_->sidePanel() == w) page_->setSidePanel(nullptr);
        page_->hubsPage()->setChosen(QString(), QString());
    });

    refreshList();
    refreshTab();
}

void HubUiController::warnAct(HubController::ActError result) {
    warn(HubMessageSource::outcomeOf(result));
}

void HubUiController::warn(const MessageSource::Outcome& outcome) {
    if (!outcome.done && !outcome.title.isEmpty() && prompts_) prompts_->warn(outcome.title, outcome.text);
}

void HubUiController::reupload(const QString& opId) {
    const WaitingOp* op = hubs_->waitingOp(opId);
    const Hub* h = op ? hubs_->hub(op->hubKey()) : nullptr;
    if (!op || !h || !transfer_ || reuploads_.contains(opId)) return;

    // From this device's copies, sealed as they went: the same blobs, so the same hashes.
    Reupload r;
    r.hubKey = op->hubKey();
    QVector<QPair<QString, FileRef>> paths;
    for (const FileRef& f : op->files) {
        const QString local = localFileId(r.hubKey, f.id, f.hash);
        QString path = utils::AttachmentImages::instance().cachedPath(local);
        if (path.isEmpty()) path = utils::AttachmentFiles::instance().cachedPath(local);
        if (path.isEmpty()) {
            if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubFilesGone"));
            return;
        }
        paths.append({ path, f });
    }
    for (const auto& [path, f] : std::as_const(paths)) {
        const QString ref = transfer_->uploadFile(path, network::AttachmentTransfer::hubTarget(h->hostFp, h->hub));
        if (ref.isEmpty()) {
            for (const QString& other : r.oldByRef.keys()) transfer_->cancelUpload(other);
            if (prompts_) prompts_->warn(text("messageBox.hubActFailed.title"), text("error.hubFilesGone"));
            return;
        }
        r.oldByRef.insert(ref, f);
    }
    reuploads_.insert(opId, r);
}

void HubUiController::pageGone() {
    // Every longer-lived sender into this controller. The session is the window's and may be gone already: its
    // connections went with it.
    const QList<const QObject*> senders{ hubs_, transfer_, calls_, messages_, gifs_,
                                         &utils::AttachmentFiles::instance(), &utils::AttachmentImages::instance(),
                                         &network::BlockedUsers::instance(), &theme::DisplayPrefs::instance(), &AvatarCache::instance() };
    for (const QObject* sender : senders)
        if (sender) QObject::disconnect(sender, nullptr, this, nullptr);
}

void HubUiController::setVoice(VoiceController* voice) {
    if (calls_ || !voice) return;
    calls_ = new HubCallSource(hubs_, voice, session_, prompts_, this);
}

// --- Moves -----------------------------------------------------------------------------------------

QVector<HubMoveDialog::Target> HubUiController::moveTargets(const QString& key) const {
    // The hub's taking-part servers as the host reports them (M1): never the host, this server by its own name.
    QVector<HubMoveDialog::Target> out;
    const Hub* h = hubs_->hub(key);
    if (!h) return out;
    for (const ServerEntry& s : hubs_->members(key).servers) {
        if (s.host || s.fp == h->hostFp) continue;
        out.append({ hubs_->wireFingerprint(s.fp), s.fp.isEmpty() ? hubs_->homeName() : hubs_->serverName(key, s.fp) });
    }
    return out;
}

HubMoveDialog* HubUiController::moveDialog() const {
    return moveDialog_.data();
}

void HubUiController::openMove(const QString& key) {
    const Hub* h = hubs_->hub(key);
    if (moveDialog_ || !h || !h->joined || h->moving || !hubs_->isOwner(key)) return;

    // The hub's servers come with its members' first page: asked for when not held, the list fills in then.
    if (hubs_->members(key).servers.isEmpty()) hubs_->fetchRanks(key);
    auto* dialog = new HubMoveDialog(h->name, moveTargets(key));
    moveDialog_ = dialog;
    moveHub_ = key;
    connect(dialog, &HubMoveDialog::moveRequested, this, [this, dialog](const QString& target) {
        const auto result = hubs_->move(moveHub_, target);
        if (result == HubController::ActError::None) {
            dialog->accept();
            return;
        }
        dialog->showError(result == HubController::ActError::Moving ? text("error.hubMoving")
                          : result == HubController::ActError::NoKey ? text("error.hubNoKey")
                          : result == HubController::ActError::Full ? text("error.hubWaitingFull") : text("error.hubNotAllowed"));
    });
    ui::Overlay::openSelfTitled(dialog, page_->window());
}

void HubUiController::confirmCancelMove(const QString& hubKey) {
    // A copy: the question waits in its own loop, and the menu that named the hub may go meanwhile.
    const QString key = hubKey;
    const Hub* h = hubs_->hub(key);
    if (!h || !h->moving || !prompts_) return;
    // One call each: names holding "%2" stay names.
    if (!prompts_->confirm(text("messageBox.hubCancelMove.title").arg(h->name),
                           text("messageBox.hubCancelMove.body").arg(hubs_->moveTargetName(*h), hubs_->hostName(*h))))
        return;
    // Moved, failed or canceled while the question was open: nothing left to cancel here.
    const Hub* now = hubs_->hub(key);
    if (!now || !now->moving) return;
    warnAct(hubs_->cancelMove(key));
}

void HubUiController::onMoveStarted(const QString& key, const QString& targetFp, const QStringList& unlinked) {
    // Said once to the owner: the move runs, and which servers cannot follow it (they leave the hub at the switch).
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    QStringList names;
    for (const QString& fp : unlinked) names << hubs_->serverName(key, fp);
    if (names.isEmpty()) moveLeaving_.remove(key);
    else if (moveLeaving_.size() < kHubsMax || moveLeaving_.contains(key)) moveLeaving_.insert(key, names);
    const QString to = hubs_->serverName(key, targetFp);
    refreshOpen();
    if (!prompts_) return;
    // One call each: names holding "%2" stay names.
    prompts_->info(text("messageBox.hubMoveStarted.title"),
                   names.isEmpty() ? text("label.hubMoveStarted").arg(h->name, to)
                                   : text("label.hubMoveStartedLeaving").arg(h->name, to, names.join(QStringLiteral(", "))));
}

void HubUiController::onHubMoved(const QString& oldKey, const QString& newKey) {
    // The notice under the hub's new key until it is closed; a pop-up of the old pair has nothing to act on.
    movedNotices_.remove(oldKey);
    moveLeaving_.remove(oldKey);
    movingSeen_.remove(oldKey);
    if (movedNotices_.size() < kHubsMax) movedNotices_.insert(newKey);
    if (moveDialog_ && moveHub_ == oldKey) moveDialog_->reject();
    if (!page_) return;  // the window closing (pageGone())

    // The open hub followed (HubController re-keyed it): the list's choice and the page under the new key.
    if (hubs_->openHub() == newKey && page_->isHubShown()) {
        session_->setCurrentHubChannel(newKey, hubs_->openChannel());
        page_->hubsPage()->setChosen(newKey, hubs_->openChannel());
        refreshOpen();
    }
}

// --- The list and the tab ------------------------------------------------------------------------------------

void HubUiController::refreshTab() {
    if (!page_) return;  // the window closing (pageGone())
    SidebarSwitch* tabs = page_->sidebarSwitch();
    tabs->setHubsShown(hubs_->anyHub());
    tabs->setHubsUnread(hubs_->anyUnread());
}

void HubUiController::refreshList() {
    if (!page_) return;  // the window closing (pageGone())
    QVector<HubsPage::Hub> joined, others;
    for (const Hub& h : hubs_->hubs()) {
        HubsPage::Hub row;
        row.key = h.key();
        row.name = h.name;
        row.host = hubs_->hostName(h);
        row.hostKey = hubs_->hostKey(h);
        row.hostIcon = hubs_->serverIconOf(h.key(), h.hostFp);
        row.offline = !h.up;
        row.servers = h.servers;
        row.members = h.members;
        row.joining = h.joining;
        row.mayJoin = h.mayJoin;
        row.mayEditChannels = h.joined && !h.moving && (hubs_->mayEditChannels(h.key()) || isHostOperator(h.key()));
        // Its owner moves it, or cancels the move until the switch.
        row.mayMove = h.joined && !h.moving && hubs_->isOwner(h.key());
        row.mayCancelMove = h.joined && h.moving && h.moving->state != QLatin1String("switching") && hubs_->isOwner(h.key());
        if (h.joined) {
            const QString blocked = calls_ ? calls_->blockedWhy(h.key()) : QString();
            for (const Channel& c : h.channels) {
                HubsPage::Channel item;
                item.id = c.id;
                item.name = c.name;
                item.announcement = c.announcement;
                item.unread = hubs_->unread(h.key(), c.id);
                item.kind = c.kind;
                if (c.isCall() && calls_) {
                    item.people = calls_->peopleOf(h.key(), c.id);
                    item.callBlocked = !blocked.isEmpty();
                    item.callTip = blocked;
                }
                row.channels.append(item);
            }
            joined.append(row);
        } else {
            others.append(row);
        }
    }
    // Only the unread counts changed: the rows' counts in place, nothing rebuilt (finding 7).
    QString shape = hubs_->homeName();
    for (const auto* group : { &joined, &others })
        for (const HubsPage::Hub& r : *group) {
            shape += QLatin1Char('\n') + r.key + r.name + r.host + (r.offline ? QLatin1Char('o') : QLatin1Char('u'))
                   + QString::number(r.servers) + QLatin1Char('/') + QString::number(r.members) + (r.joining ? QLatin1Char('j') : QLatin1Char('-'))
                   + (r.mayJoin ? QLatin1Char('m') : QLatin1Char('-')) + (r.mayEditChannels ? QLatin1Char('e') : QLatin1Char('-'))
                   + (r.mayMove ? QLatin1Char('v') : QLatin1Char('-')) + (r.mayCancelMove ? QLatin1Char('c') : QLatin1Char('-'))
                   + QString::fromLatin1(r.hostKey.toHex()) + r.hostIcon;
            for (const HubsPage::Channel& c : r.channels)
                shape += QLatin1Char('|') + c.id + c.name + QString::number(int(c.kind)) + (c.callBlocked ? QLatin1Char('b') : QLatin1Char('-')) + c.callTip;
        }
    if (shape == listShape_) {
        for (const HubsPage::Hub& r : std::as_const(joined))
            for (const HubsPage::Channel& c : r.channels) {
                page_->hubsPage()->setUnread(r.key, c.id, c.unread);
                if (c.isCall()) page_->hubsPage()->setCallPeople(r.key, c.id, c.people);
            }
        return;
    }
    listShape_ = shape;
    page_->hubsPage()->setHubs(hubs_->homeName(), joined, others);
}

void HubUiController::confirmLeave(const QString& hubKey) {
    const Hub* h = hubs_->hub(hubKey);
    if (!h || !h->joined || !prompts_) return;
    // One call each: names holding "%2" stay names.
    if (!prompts_->confirm(text("messageBox.hubLeave.title").arg(h->name), text("messageBox.hubLeave.body").arg(hubs_->hostName(*h))))
        return;
    hubs_->leave(hubKey);
}

// --- Opening -------------------------------------------------------------------------------------------------

void HubUiController::openChannel(const QString& hubKey, const QString& channelId) {
    // Neither a channel nor a conversation is the open one: their lists show none chosen.
    page_->clearChosenRows();
    session_->clearPlace();
    if (leavePlace_) leavePlace_();

    if (!hubs_->open(hubKey, channelId)) return;
    session_->setCurrentHubChannel(hubKey, channelId);
    page_->showHub();
    showRows(true);
    page_->sidebarSwitch()->setPage(SidebarSwitch::Page::Hubs);
    page_->hubsPage()->setChosen(hubKey, channelId);
    // A call channel's panels as a channel's, its call asked for.
    if (const Channel* c = hubs_->channel(hubKey, channelId); c && c->isCall()) page_->showChannelView(c->kind);
    if (calls_) calls_->listCalls(hubKey);
    refreshOpen();

    // After whatever the channel's leaving set in the header on its way out.
    QTimer::singleShot(0, this, [this] {
        if (page_->isHubShown()) applyBar();
    });
}

void HubUiController::openJoin(const QString& hubKey) {
    if (joinDialog_) return;
    const Hub* h = hubs_->hub(hubKey);
    if (!h || h->joined) return;

    HubJoinDialog::Facts f;
    f.hub = h->name;
    f.description = h->description;
    f.host = hubs_->hostName(*h);
    f.hostKey = hubs_->hostKey(*h);
    f.hostIcon = hubs_->serverIconOf(hubKey, h->hostFp);
    f.servers = h->servers;
    f.members = h->members;
    f.channels = h->channelCount >= 0 ? h->channelCount : h->channels.isEmpty() ? -1 : int(h->channels.size());
    f.home = hubs_->homeName();
    f.address = session_->user().username() + QLatin1Char('@') + hubs_->homeName();
    if (h->hostFp.isEmpty()) {
        f.chips.append({ f.home, text("label.hubChipHostYou").arg(f.home), f.hostKey, QString() });
    } else {
        f.chips.append({ f.host, text("label.hubChipHost").arg(f.host), f.hostKey, f.hostIcon });
        f.chips.append({ f.home, text("label.hubChipYou").arg(f.home), hubs_->serverKeyOf(hubKey, QString()), QString() });
    }

    auto* dialog = new HubJoinDialog(f);
    joinDialog_ = dialog;
    connect(dialog, &QDialog::accepted, this, [this, hubKey] { hubs_->join(hubKey); });
    ui::Overlay::openSelfTitled(dialog, page_->window());
}

void HubUiController::applyBar() {
    if (!page_) return;  // the window closing (pageGone())
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c) return;
    page_->channelBar()->setHub(c->announcement, c->name, h->name, hubs_->hostName(*h), hubs_->hostKey(*h),
                                hubs_->serverIconOf(h->key(), h->hostFp));
    if (c->isCall())
        page_->channelBar()->setHubCall(c->kind == model::ChannelType::Voice ? model::ChannelType::Voice : model::ChannelType::Streaming);
    // A streaming channel's buttons and tabs after the bar was set (setHub() clears its tabs).
    emit barApplied();
}

void HubUiController::refreshOpen() {
    if (!page_) return;  // the window closing (pageGone())
    if (!hubs_->isOpen() || !page_->isHubShown()) return;
    const Hub* h = hubs_->hub(hubs_->openHub());
    const Channel* c = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    if (!h || !c) return;
    HubBanners* bar = banners();
    const QString host = hubs_->hostName(*h);

    applyBar();
    bar->setOffline(!h->up, host, h->name, h->since);
    bar->setCallNote(c->isCall() && calls_ ? calls_->blockedWhy(h->key()) : QString());

    // A move: its banner while it runs, posting paused; once it moved, the notice until it is closed.
    const bool moving = h->moving.has_value();
    if (moving) {
        const QString to = hubs_->moveTargetName(*h);
        const QLocale locale;
        // One call each: names holding "%2" stay names.
        const QString line = h->moving->state == QLatin1String("asked") ? text("label.hubMovingAsked").arg(to)
                           : h->moving->state == QLatin1String("switching") ? text("label.hubMovingSwitching").arg(to)
                           : h->moving->total > 0 ? text("label.hubMovingCopyingOf").arg(locale.toString(h->moving->done),
                                                                                           locale.toString(h->moving->total))
                                                  : text("label.hubMovingCopying");
        // The owner was told which servers cannot follow when the move started: the banner keeps saying it. A member whose
        // own server cannot follow is told so too.
        QStringList leaving = moveLeaving_.value(h->key());
        if (leaving.isEmpty() && h->moving->leaving) leaving << hubs_->homeName();
        bar->setMoving(text("label.hubMovingBanner").arg(h->name, to),
                        leaving.isEmpty() ? line : line + QLatin1Char('\n') + text("label.hubMovingLeaving").arg(leaving.join(QStringLiteral(", "))),
                        h->moving->done, h->moving->total);
    } else if (movedNotices_.contains(h->key())) {
        bar->setMovedNotice(text("label.hubMovedNotice").arg(h->name, host));
    } else {
        bar->hideMoveBanner();
    }
    // The servers that leave are forgotten once a move seen running ends (moved, failed or cancelled).
    if (moving) movingSeen_.insert(h->key());
    else if (movingSeen_.remove(h->key())) moveLeaving_.remove(h->key());
    list()->setChannelName(QString());

    // Files while the hub's cap allows them (F7): "Files up to N MB" with the host's name, as a remote DM says its cap.
    const qint64 cap = hubs_->mayPost(h->key(), c->id) ? messages_->maxFileBytes(homeMaxBytes_) : 0;
    const int mb = cap > 0 ? int(std::max<qint64>(1, cap / (1024 * 1024))) : 0;
    composer()->setAttachmentsEnabled(cap > 0 && transfer_);
    // GIFs as a channel's composer has them: uploaded to the hub, so only while it takes files.
    composer()->setGifEnabled(cap > 0 && transfer_ && gifs_);

    // One call each: names holding "%2" stay names.
    if (moving)
        setComposer(text("placeholder.hubMoving").arg(h->name), text("label.hubStoredOn").arg(host), false, false);
    else if (!hubs_->mayPost(h->key(), c->id))
        setComposer(text("placeholder.hubAdminsOnly").arg(c->name), text("label.hubStoredOn").arg(host), false, false);
    else if (!h->up)
        setComposer(text("placeholder.hubMessageOffline").arg(c->name, host),
                          mb > 0 ? text("label.hubFilesHostOffline").arg(mb) : text("label.hubHostOfflineShort"), true, true);
    else
        setComposer(text("placeholder.hubMessage").arg(c->name, h->name),
                          mb > 0 ? text("label.hubFilesStoredOn").arg(QString::number(mb), host) : text("label.hubStoredOn").arg(host), false, true);
    refreshSide();
}

// --- The posts -----------------------------------------------------------------------------------------------

void HubUiController::onRowsShown() {
    if (!page_) return;  // the window closing (pageGone())
    const Hub* h = hubs_->hub(hubs_->openHub());
    if (!h) return;

    // History missing while the host is away: "History is on <host>" over what waits.
    banners()->setHistoryMissing(hubs_->historyMissing() || (!h->up && hubs_->posts().isEmpty()), hubs_->hostName(*h), hubs_->homeName());

    // A post the Search page asked for, once its channel's newest page is in (older ones are not looked for).
    if (!jumpPost_.isEmpty() && !hubs_->historyLoading()) {
        const QString post = jumpPost_, root = jumpRoot_;
        jumpPost_.clear();
        jumpRoot_.clear();
        QTimer::singleShot(0, this, [this, post, root] { jumpTo(post, root); });
    }
}

void HubUiController::openFound(const QString& channelId, const QString& postId, const QString& threadRoot) {
    const QString key = hubs_->openHub();
    if (!hubs_->channel(key, channelId)) return;
    if (channelId != hubs_->openChannel() || !page_->isHubShown()) {
        // Its channel first (the search is the hub's, it stays); the post once the channel's posts are in.
        jumpPost_ = postId;
        jumpRoot_ = threadRoot;
        openChannel(key, channelId);
        return;
    }
    if (!jumpTo(postId, threadRoot)) {
        jumpPost_ = postId;
        jumpRoot_ = threadRoot;
    }
}

bool HubUiController::jumpTo(const QString& postId, const QString& threadRoot) {
    // A reply: its thread, from the root held (the list's, a pin, a root listed, or found).
    if (!threadRoot.isEmpty()) {
        if (!hubs_->findPost(threadRoot)) return false;
        openThread(threadRoot);
        return true;
    }
    const int row = messages_->rows()->rowForMessageId(postId);
    if (row < 0 || !page_->isHubShown()) return false;
    list()->flash(messages_->rows()->index(row));
    return true;
}

// --- The side panel ------------------------------------------------------------------------------------------

bool HubUiController::threadShown() const {
    return messages_ && threadPanel_->view()->model() == messages_->threadRows();
}

void HubUiController::showThread(bool shown) {
    if (shown == threadShown()) return;
    hubs_->setMembersShown(!shown);
    if (shown) {
        page_->setThreadInMiddle(false);
        lists_->showListModel(threadPanel_->view(), messages_->threadRows());
    } else {
        if (!hubs_->openThreadRoot().isEmpty()) hubs_->closeThread();
        releaseThreadPanel();
    }
    refreshSide();
    if (shown) refreshThread();
}

SearchSource* HubUiController::searchSource() const {
    return searchSource_;
}

void HubUiController::refreshSide() {
    if (!page_ || !hubs_->isOpen() || !page_->isHubShown()) return;  // !page_: the window closing (pageGone())

    // The open thread over the Pinned and Threads lists (they come back from their buttons); a streaming channel's
    // People and Chat; the members column otherwise.
    const Channel* open = hubs_->channel(hubs_->openHub(), hubs_->openChannel());
    QWidget* shown = open && open->kind == model::ChannelType::Streaming ? static_cast<QWidget*>(page_->streamSide()) : nullptr;
    if (threadShown()) {
        shown = threadPanel_;
        page_->show(ChatPage::RightPanel::Pins, false);
        page_->show(ChatPage::RightPanel::Threads, false);
    }
    page_->setSidePanel(shown);
    members_->refresh();
}

// --- Pins, threads and the open thread --------------------------------------------------------------

void HubUiController::releaseThreadPanel() {
    // The channel's own thread rows again, and its composer as a channel's thread has it.
    lists_->showListModel(threadPanel_->view(), nullptr);
    DynQTextEdit* input = threadPanel_->input();
    input->clear();
    input->setCapLine(QString());
    input->setGifEnabled(true);
}

void HubUiController::openThread(const QString& rootPostId) {
    if (!hubs_->openThread(rootPostId)) return;
    showThread(true);
    // Once the panel is laid out beside the channel: a hidden widget takes no focus.
    QTimer::singleShot(0, this, [this] { if (page_ && threadShown()) threadPanel_->input()->setFocus(); });
}

void HubUiController::refreshThread() {
    if (!page_) return;  // the window closing (pageGone())
    const auto root = hubs_->threadRootPost();
    if (!hubs_->isOpen() || !root) return;
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    const Channel* c = hubs_->channel(key, hubs_->openChannel());
    if (!h || !c) return;

    // The header: "Thread" over "#lobby · 3 replies".
    const QString replies = HubThreadSource::repliesText(root->replies);
    // One call: a name holding "%2" stays a name.
    threadPanel_->setHubThread(text("label.hubThread"), text("label.hubThreadLine").arg(c->name, replies));
    // Replies pause too while the hub moves.
    threadPanel_->input()->setPlaceholderText(h->moving ? text("placeholder.hubMoving").arg(h->name) : text("placeholder.hubReplyInThread"));
    threadPanel_->input()->setEnabled(!h->moving);
    // Files in replies too (review 13), with the channel's cap line.
    const qint64 cap = messages_->maxFileBytes(homeMaxBytes_);
    const int mb = cap > 0 ? int(std::max<qint64>(1, cap / (1024 * 1024))) : 0;
    threadPanel_->input()->setAttachmentsEnabled(cap > 0 && transfer_);
    threadPanel_->input()->setGifEnabled(cap > 0 && transfer_ && gifs_);
    threadPanel_->input()->setCapLine(h->up ? (mb > 0 ? text("label.hubFilesStoredOn").arg(QString::number(mb), hubs_->hostName(*h)) : QString())
                                            : (mb > 0 ? text("label.hubFilesHostOffline").arg(mb) : text("label.hubHostOfflineShort")));
}

// --- The members' menu, bans and channels -----------------------------------------------------------

QMenu* HubUiController::openMemberMenu(const QString& fp, const QString& userId, const QPoint& globalPos) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h || hubs_->isSelf(fp, userId)) return nullptr;
    const Rank me = hubs_->myRank(key);
    const Rank them = hubs_->rankOf(key, fp, userId);

    using synapsys::ui::menuIcon;
    auto* menu = new synapsys::ui::Menu(page_);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    // Their card and a conversation first, as the members list's menu has them.
    const auto home = [](const char* key) { return QCoreApplication::translate("UiController", key); };
    connect(menu->addAction(menuIcon(u"user"), home("contextAction.profile.text")), &QAction::triggered, this,
            [this, fp, userId, globalPos] { showCard(fp, userId, QRect(globalPos, QSize(1, 1)), true); });
    if (const Card* c = hubs_->card(key, fp, userId); c && lists_) {
        const bool here = fp.isEmpty() || fp == hubs_->ownFingerprint();
        const auto server = here ? std::nullopt : synapsys::network::PlexusPeersStore::instance().byFingerprint(fp);
        const QString peer = here ? userId : server && server->linked ? network::peer::remoteKey(server->tag, userId) : QString();
        const QString username = c->username;
        if (!peer.isEmpty())
            connect(menu->addAction(menuIcon(u"dm"), home("contextAction.sendMessage.text")), &QAction::triggered, this,
                    [this, peer, username] { emit lists_->requestStartDm(peer, username); });
    }
    menu->addSeparator();

    // Ranks: the owner makes admins; admins and up make moderators and take a role back (E2).
    if (maySetRank(me, them, Rank::Admin))
        connect(menu->addAction(menuIcon(u"shield-check"), text("action.hubMakeAdmin")), &QAction::triggered, this,
                [this, key, fp, userId] { warnAct(hubs_->setRank(key, fp, userId, Rank::Admin)); });
    if (maySetRank(me, them, Rank::Moderator))
        connect(menu->addAction(menuIcon(u"shield"), text("action.hubMakeModerator")), &QAction::triggered, this,
                [this, key, fp, userId] { warnAct(hubs_->setRank(key, fp, userId, Rank::Moderator)); });
    if (them != Rank::Member && maySetRank(me, them, Rank::Member))
        connect(menu->addAction(menuIcon(u"roles"), text("action.hubRemoveRole")), &QAction::triggered, this,
                [this, key, fp, userId] { warnAct(hubs_->setRank(key, fp, userId, Rank::Member)); });

    // Add friend: a member here, or one of a server linked here; hidden for friends and servers without friend requests.
    if (const Card* c = hubs_->card(key, fp, userId)) {
        const bool here = fp.isEmpty() || fp == hubs_->ownFingerprint();
        const auto server = here ? std::nullopt : synapsys::network::PlexusPeersStore::instance().byFingerprint(fp);
        if (here || server)
            synapsys::ui::friends::addEntry(*menu, here ? QString() : fp, userId, c->username, here ? QString() : server->alias);
    }

    // Taking them out goes last, after a line, in red.
    QList<QAction*> dangerous;
    if (mayKick(me, them)) {
        QAction* kick = synapsys::ui::Menu::markDanger(menu->addAction(text("action.hubKick")), u"leave");
        connect(kick, &QAction::triggered, this, [this, key, fp, userId] { warnAct(hubs_->kick(key, fp, userId)); });
        dangerous << kick;
    }
    if (mayBan(me, them)) {
        QAction* ban = synapsys::ui::Menu::markDanger(menu->addAction(text("action.hubBan")), u"block");
        connect(ban, &QAction::triggered, this, [this, fp, userId] { confirmBan(fp, userId); });
        dangerous << ban;
    }
    // This server's operator blocks a person of another server, linked or not (17g-6a E2E): Settings lists linked ones only.
    if (!fp.isEmpty() && isOperator_ && isOperator_() && plexusSend_) {
        // One call: a name holding "%2" stays a name.
        QAction* block = synapsys::ui::Menu::markDanger(menu->addAction(text("action.hubBlockOn").arg(hubs_->homeName())), u"block");
        connect(block, &QAction::triggered, this, [this, fp, userId] { confirmBlock(fp, userId); });
        dangerous << block;
    }
    if (!dangerous.isEmpty()) {
        for (QAction* action : std::as_const(dangerous)) menu->removeAction(action);
        if (!menu->isEmpty()) menu->addSeparator();
        menu->addActions(dangerous);
    }
    if (menu->isEmpty()) {
        menu->deleteLater();
        return nullptr;
    }
    popUpInWindow(menu, globalPos);
    return menu;
}

void HubUiController::confirmBan(const QString& fp, const QString& userId) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h) return;
    auto* dialog = new HubBanDialog(hubs_->trust().addressOf(key, fp, userId), h->name);
    connect(dialog, &QDialog::accepted, this, [this, dialog, key, fp, userId] {
        warnAct(hubs_->ban(key, fp, userId, dialog->removePosts()));
    });
    ui::Overlay::openSelfTitled(dialog, page_->window());
}

void HubUiController::confirmBlock(const QString& fp, const QString& userId) {
    const QString key = hubs_->openHub();
    const Hub* h = hubs_->hub(key);
    if (!h || fp.isEmpty() || !plexusSend_ || !isOperator_ || !isOperator_()) return;
    auto* dialog = new HubBlockDialog(hubs_->trust().addressOf(key, fp, userId), hubs_->homeName(), h->name, h->hostFp.isEmpty());
    connect(dialog, &QDialog::accepted, this, [this, fp, userId] {
        // The fingerprint as the wire writes it; this server's own people are never offered.
        const QString wire = hubs_->wireFingerprint(fp);
        if (wire.isEmpty() || !plexusSend_) return;
        blockPending_ = fp + QLatin1Char('/') + userId;
        plexusSend_(MAGIC_PLEXUS_USER_BLOCK, QJsonObject{ { "fingerprint", synapsys::ui::plexus::fingerprintWire(wire) }, { "userId", userId },
                                                         { "blocked", true } });
    });
    ui::Overlay::openSelfTitled(dialog, page_->window());
}

void HubUiController::onUserBlockAnswered(const QJsonObject& obj) {
    if (blockPending_.isEmpty() || !obj.value(QLatin1String("blocked")).toBool(true)) return;
    blockPending_.clear();
    const bool success = obj.value(QLatin1String("status")).toString().toLower() == QLatin1String("success");
    if (success) {
        // This server now keeps their posts out of what it passes on: what is shown is fetched again without them.
        hubs_->reloadOpen();
        return;
    }
    if (prompts_)
        prompts_->warn(text("messageBox.hubBlockFailed.title"),
                       text("error.hubBlockFailed").arg(errorWord(obj.value(QLatin1String("error"))).isEmpty()
                                                            ? QStringLiteral("SERVER_ERROR") : errorWord(obj.value(QLatin1String("error")))));
}

bool HubUiController::isHostOperator(const QString& key) const {
    const Hub* h = hubs_->hub(key);
    if (!h || !h->hostFp.isEmpty()) return false;
    return isOperator_ ? isOperator_() : false;
}

HubChannelsDialog* HubUiController::channelsDialog() const {
    return channelsDialog_.data();
}

void HubUiController::openChannels(const QString& key) {
    const Hub* h = hubs_->hub(key);
    if (channelsDialog_ || !h || !h->joined) return;
    const bool operatorPath = isHostOperator(key);
    if (!operatorPath && !hubs_->mayEditChannels(key)) return;

    auto* dialog = new HubChannelsDialog(h->hub, h->name);
    channelsDialog_ = dialog;
    channelsHub_ = key;
    dialog->setOperator(operatorPath);
    dialog->setChannels(h->channels);
    // The host's operator keeps it as Settings does; a hub admin from any server with signed acts (C6).
    connect(dialog, &HubChannelsDialog::channelRequested, this, [this, key, operatorPath](const QJsonObject& body) {
        if (operatorPath) {
            hubs_->operatorChannel(body);
            return;
        }
        if (body.value(QLatin1String("op")).toString() == QLatin1String("settings")) return;  // the operator's alone
        const auto result = hubs_->channelAct(key, body.value(QLatin1String("op")).toString(), body.value(QLatin1String("channel")).toString(),
                                              body.value(QLatin1String("name")).toString(), body.value(QLatin1String("type")).toString(),
                                              body.contains(QLatin1String("position")) ? body.value(QLatin1String("position")).toInt(-1) : -1);
        if (channelsDialog_) {
            channelsDialog_->showError(result == HubController::ActError::None ? QString()
                                       : result == HubController::ActError::NotAllowed ? text("error.hubNotAllowed")
                                       : result == HubController::ActError::NoKey ? text("error.hubNoKey")
                                       : result == HubController::ActError::Full ? text("error.hubWaitingFull") : HubMessageSource::errorText(QString()));
        }
    });
    ui::Overlay::openSelfTitled(dialog, page_->window());
}

// --- A member's card and a post's menu -----------------------------------------------------------------

void HubUiController::showCard(const QString& fp, const QString& userId, const QRect& anchor, bool leftOf) {
    const QString key = hubs_->openHub();
    const Card* c = hubs_->card(key, fp, userId);
    if (!c || !lists_) return;

    // This server's people: the card this server shows them with; another server's (or one who left): name@alias.
    const bool here = fp.isEmpty() || fp == hubs_->ownFingerprint();
    if (here && lists_->showMemberCardAt(userId.toULongLong(), anchor, leftOf)) return;
    const QString server = here ? hubs_->homeName() : hubs_->serverName(key, fp);
    const auto linked = here ? std::nullopt : network::PlexusPeersStore::instance().byFingerprint(fp);
    MemberCard::Info info;
    info.userId = standInNumber(here ? QString() : fp, userId);
    info.username = c->username + QLatin1Char('@') + server;
    info.displayName = c->displayName;
    info.avatarBase64 = c->avatarHash.isEmpty() ? QString() : utils::AvatarStore::instance().get(c->avatarHash);
    MemberCardView::Remote remote;
    remote.blockKey = here ? userId
                           : network::peer::remoteKey(network::peer::tagOfServerKey(hubs_->serverKeyOf(key, fp)), userId);
    remote.fp = here ? QString() : fp;
    remote.userId = userId;
    remote.username = c->username;
    remote.alias = linked ? linked->alias : QString();
    remote.message = linked && linked->linked;
    remote.peer = remote.message ? network::peer::remoteKey(linked->tag, userId) : QString();
    info.remote = remote;
    if (!c->avatarHash.isEmpty() && info.avatarBase64.isEmpty()) hubs_->wantPicture(key, *c);
    lists_->showCardAt(info, anchor, leftOf);
}

}
