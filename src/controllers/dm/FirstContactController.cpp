/**
 * @file FirstContactController.cpp
 * @brief Implementation of FirstContactController.h.
 * @author SashexSRB
 */

#include "FirstContactController.h"
#include "src/controllers/dm/DmNames.h"

#include "src/controllers/dm/DmConversationController.h"
#include "src/store/dm/DmConversations.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/store/dm/DmPeerIdentityStore.h"
#include "src/model/PeerRef.h"
#include "src/store/PlexusPeersStore.h"
#include "src/store/FirstContactStore.h"
#include "src/network/ServerAddress.h"
#include "src/network/SocketManager.h"
#include "src/session/ClientSession.h"
#include "src/ui/dm/ContactLinkDialog.h"
#include "src/ui/dm/SafetyNumberDialog.h"
#include "src/ui/dm/ShareContactDialog.h"
#include "src/ui/chat/ChannelBar.h"
#include "src/ui/dm/DmConversationsModel.h"
#include "src/ui/people/UsersTreeModel.h"
#include "src/ui/dm/DmConversationsView.h"
#include "src/ui/pages/chat/ChatPage.h"
#include "src/ui/shell/Overlay.h"
#include "src/ui/prompts/IUserPrompts.h"
#include "src/shared/UsernamePolicy.h"
#include "ui_chatPage.h"

#include <QCoreApplication>
#include <QDebug>
#include <QJsonObject>
#include <QTimer>

#include <exception>
#include <utility>

using synapsys::network::ContactLink;
using synapsys::network::FirstContactStore;
namespace contact = synapsys::network::contact;

namespace synapsys::controller {

namespace {
    QString text(const char* key) {
        return QCoreApplication::translate("FirstContactController", key);
    }

    /** @return Its own title, with the cross beside it, as the device pop-ups open. */
    ui::OverlayOptions popUpOptions() {
        ui::OverlayOptions options;
        options.heading = false;
        return options;
    }
}

FirstContactController::FirstContactController(session::ClientSession* session, DmSessionController* sessions,
                                               DmMessageController* messages, DmConversationController* conversations,
                                               network::SocketManager* socket, UsersTreeModel* members, ChatPage* page,
                                               ui::IUserPrompts* prompts, QObject* parent)
    : QObject(parent), session_(session), sessions_(sessions), messages_(messages), conversations_(conversations),
      socket_(socket), members_(members), page_(page), prompts_(prompts) {}

void FirstContactController::connectSignals() {
    connect(&sessions_->trust(), &DmPeerTrust::identityFetched, this, &FirstContactController::onIdentityFetched);
    connect(&sessions_->trust(), &DmPeerTrust::identityFetchFailed, this, &FirstContactController::onIdentityFailed);
    connect(&sessions_->lookup(), &DmRemoteLookup::linkChecked, this, &FirstContactController::onRemoteLinkChecked);

    // The open conversation's banner and header: when it changes, its verified state, its row, a banner dismissed.
    auto later = [this] { QMetaObject::invokeMethod(this, &FirstContactController::refresh, Qt::QueuedConnection); };
    connect(session_, &session::ClientSession::currentDmPeerChanged, this, later);
    connect(session_, &session::ClientSession::currentChannelChanged, this, later);
    connect(session_, &session::ClientSession::cleared, this, [this] {
        reset();
        refresh();
    });
    // A connection that ends answers nothing asked on it: a link being checked says it could not be, quietly.
    connect(socket_, &network::SocketManager::connectionEnded, this, [this] {
        checks_.clear();
        const bool asking = link_ && (link_->userId || link_->remote);
        if (asking && link_->dialog) link_->dialog->setState(ContactLinkDialog::State::Failed);
        if (asking) link_.reset();
    });

    DmConversationsModel* model = conversations_->model();
    connect(model, &QAbstractItemModel::dataChanged, this, later);
    connect(model, &QAbstractItemModel::rowsInserted, this, later);
    connect(model, &QAbstractItemModel::rowsRemoved, this, later);
    connect(&FirstContactStore::instance(), &FirstContactStore::hintsChanged, this, later);

    if (!page_) return;
    connect(page_, &ChatPage::firstContactCompareClicked, this, [this] {
        const QString peer = session_->currentDmPeerId();
        if (!peer.isEmpty()) sessions_->trust().showWords(peer);
    });
    connect(page_, &ChatPage::firstContactDismissClicked, this, [this] {
        const QString peer = session_->currentDmPeerId();
        if (!peer.isEmpty()) FirstContactStore::instance().setHintDismissed(peer, true);
        refresh();
    });
    connect(page_->channelBar(), &ChannelBar::verifyClicked, this, [this] {
        const QString peer = session_->currentDmPeerId();
        if (!peer.isEmpty()) sessions_->trust().showWords(peer);
    });

    // A request held until verified, under Requests: verify it, or decline it.
    DmConversationsView* list = page_->form()->dmConversationsView;
    connect(list, &DmConversationsView::heldRequestSelected, this, &FirstContactController::verifyHeld);
    connect(list, &DmConversationsView::heldRequestDeclined, sessions_, &DmSessionController::declineHeld);
}

bool FirstContactController::ready() const {
    return session_->isAuthenticated() && !session_->dmAccountId().isEmpty() && !session_->dmMasterKey().isEmpty()
        && !session_->dmIdentity().dhPublicKey.isEmpty();
}

void FirstContactController::reset() {
    stopWaitingForPeers();
    if (link_ && link_->dialog) link_->dialog->reject();
    link_.reset();
    queuedLink_.clear();
    checks_.clear();
}

// --- Share my contact -------------------------------------------------------------------

QString FirstContactController::ownLink() const {
    if (!ready() || !server_) return {};
    const std::optional<Server> server = server_();
    if (!server || server->pinnedKey.isEmpty()) return {};

    // The address as the user connects to it, in its canonical form; the name and both fingerprints.
    const std::optional<network::ServerAddress> address =
        network::ServerAddress::parse(network::ServerAddress{ server->host, server->port }.text());
    if (!address) return {};

    // The form by server key: the label is this server's name as a hint; the server part decides.
    ContactLink link;
    link.form = ContactLink::Form::Server;
    link.label = contact::labelFor(homeName_ ? homeName_() : address->host);
    link.username = session_->user().username();
    link.identityFp = contact::identityFingerprint(session_->dmIdentity().dhPublicKey, session_->dmIdentity().signPublicKey);
    link.serverFp = contact::serverFingerprint(server->pinnedKey);

    // Only what reads back as itself: a link the other side's parser would refuse is not offered.
    const QString out = link.text();
    const std::optional<ContactLink> back = ContactLink::parse(out);
    return back && back->text() == out ? out : QString();
}

QString FirstContactController::linkFor(const QString& peer) const {
    namespace peerref = network::peer;
    if (!ready() || !peerref::isRemote(peer) || peerref::isUnanswered(peer)) return {};

    // Only someone verified: a link vouches for keys, so it is never made from keys taken on first use.
    const auto identity = network::DmPeerIdentityStore::load(session_->dmAccountId(), peer, session_->dmMasterKey());
    if (!identity.isValid() || !identity.verified) return {};

    // Their server as it is known here: its key for the server part, its alias as the label.
    const auto server = network::PlexusPeersStore::instance().byTag(peerref::tagOf(peer));
    const QString name = network::PlexusPeersStore::instance().nameOf(peer);
    if (!server || !peerref::isAlias(server->alias) || !utils::isValidUsername(name)) return {};

    ContactLink link;
    link.form = ContactLink::Form::Server;
    link.label = server->alias;
    link.username = name;
    link.identityFp = contact::identityFingerprint(identity.dhPublicKey, identity.signPublicKey);
    link.serverFp = contact::serverFingerprint(server->key);

    const QString out = link.text();
    const std::optional<ContactLink> back = ContactLink::parse(out);
    return back && back->text() == out ? out : QString();
}

QString FirstContactController::notLinkedLabel(const QString& linkText) const {
    const std::optional<ContactLink> link = ContactLink::parse(linkText);
    if (!link || link->form != ContactLink::Form::Server) return {};
    const std::optional<Server> server = server_ ? server_() : std::nullopt;
    const contact::LinkResolution resolved = contact::resolveServer(*link, server ? server->pinnedKey : QByteArray(), knownServers());
    return resolved.route == contact::LinkRoute::NotLinked ? link->label : QString();
}

void FirstContactController::rememberLinkServer(const QString& peer, const QString& serverFpHex) {
    try {
        network::DmPeerIdentityStore::setLinkServer(session_->dmAccountId(), peer, session_->dmMasterKey(), serverFpHex);
    } catch (const std::exception& e) {
        qWarning() << "Contact link: could not keep the link's server beside the pin:" << e.what();
    }
}

QList<network::contact::KnownServer> FirstContactController::knownServers() {
    QList<network::contact::KnownServer> out;
    for (const network::PlexusPeersStore::Server& s : network::PlexusPeersStore::instance().linked())
        out.append({ s.fingerprint, s.tag, s.alias, s.linked, s.dm, s.logForked });
    return out;
}

void FirstContactController::openShare() {
    if (!page_) return;
    const QString link = ownLink();
    if (link.isEmpty()) {
        prompts_->warn(text("messageBox.contactLinkNotReady.title"), text("messageBox.contactLinkNotReady.body"));
        return;
    }
    ui::Overlay::open(new ShareContactDialog(link), page_->window(), popUpOptions());
}

// --- Opening a link -----------------------------------------------------------------------

quint64 FirstContactController::userIdOf(const QString& username) const {
    if (!members_) return 0;

    // The name exactly, else the name in any case: the server refuses two that differ only so.
    quint64 loose = 0;
    const model::Roster& roster = members_->members();
    for (auto it = roster.constBegin(); it != roster.constEnd(); ++it) {
        if (it->username == username) return it.key();
        if (!loose && it->username.compare(username, Qt::CaseInsensitive) == 0) loose = it.key();
    }
    return loose;
}

void FirstContactController::openLink(const QString& linkText) {
    openLinkNow(linkText, true);
}

void FirstContactController::waitForPeers(const QString& linkText) {
    // Asked for once more; taken again once they came, or after 10 s whatever came (as a typed lookup waits).
    stopWaitingForPeers();
    peersWaitLink_ = linkText;
    peersWait_ = connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, [this] {
        if (network::PlexusPeersStore::instance().fetched()) resumeAfterPeers();
    });
    const quint64 round = ++peersWaitRound_;
    QTimer::singleShot(10000, this, [this, round] {
        if (round == peersWaitRound_ && !peersWaitLink_.isEmpty()) resumeAfterPeers();
    });
    socket_->sendPlexusDmFrame(MAGIC_PLEXUS_PEERS_FETCH, QJsonObject());
}

void FirstContactController::stopWaitingForPeers() {
    if (peersWait_) disconnect(peersWait_);
    peersWait_ = {};
    peersWaitLink_.clear();
    ++peersWaitRound_;
}

void FirstContactController::resumeAfterPeers() {
    const QString text = peersWaitLink_;
    stopWaitingForPeers();
    if (!text.isEmpty()) openLinkNow(text, false);
}

void FirstContactController::openLinkNow(const QString& linkText, bool mayWait) {
    const std::optional<ContactLink> link = ContactLink::parse(linkText);
    if (!link) {
        prompts_->warn(text("messageBox.notContactLink.title"), text("messageBox.notContactLink.body"));
        return;
    }

    // Before the sign-in has finished: once it has (AppController calls this again then).
    if (!ready() || !page_) {
        queuedLink_ = link->text();
        return;
    }
    queuedLink_.clear();

    // One at a time: a link opened while another is checked takes its place.
    if (link_ && link_->dialog) link_->dialog->reject();
    link_.reset();

    // The server first: this one, with the key the link pins, or one it links with, by the link's server part
    //; nothing is asked of any server otherwise.
    const std::optional<Server> server = server_ ? server_() : std::nullopt;
    const contact::LinkResolution resolved = contact::resolveServer(*link, server ? server->pinnedKey : QByteArray(), knownServers());
    enum class Route { Here, Linked, OtherServer, ServerMismatch, NotLinked };
    Route route = Route::NotLinked;
    if (link->form == ContactLink::Form::Address) {
        // By address: this server as saved, with its pinned key; else a linked server with that key.
        const contact::ServerCheck check = server ? contact::checkServer(*link, server->host, server->port, server->pinnedKey)
                                                  : contact::ServerCheck::OtherServer;
        route = check == contact::ServerCheck::Same       ? Route::Here
              : check == contact::ServerCheck::WrongKey   ? Route::ServerMismatch
              : resolved.route == contact::LinkRoute::Linked ? Route::Linked
                                                             : Route::OtherServer;
    } else {
        route = resolved.route == contact::LinkRoute::Home     ? Route::Here
              : resolved.route == contact::LinkRoute::Linked   ? Route::Linked
                                                               : Route::NotLinked;
    }

    // No server this one links with matches, but the linked servers are not known yet (right after the start): waited for.
    if (mayWait && (route == Route::NotLinked || route == Route::OtherServer) && !network::PlexusPeersStore::instance().fetched()) {
        waitForPeers(link->text());
        return;
    }
    stopWaitingForPeers();

    // Someone on a linked server is shown as name@alias, under that server's alias here whatever the label says.
    const bool remote = route == Route::Linked;
    auto* dialog = new ContactLinkDialog(remote ? network::peer::shown(link->username, QString(), resolved.alias) : link->username,
                                         remote ? resolved.alias : link->authority());
    dialog->setHome(homeName_ ? homeName_() : QString());
    ui::Overlay::open(dialog, page_->window(), popUpOptions());
    link_ = PendingLink{ *link, 0, dialog, remote, resolved.alias };

    auto conclude = [this, dialog](ContactLinkDialog::State state) {
        dialog->setState(state);
        link_.reset();
        emit linkChecked(static_cast<int>(state));
    };

    if (route == Route::OtherServer) return conclude(ContactLinkDialog::State::OtherServer);
    if (route == Route::NotLinked) return conclude(ContactLinkDialog::State::NotLinked);
    if (route == Route::ServerMismatch) {
        qWarning() << "Contact link: the server answers with another key than the link pins";
        return conclude(ContactLinkDialog::State::ServerMismatch);
    }

    // On a linked server: looked up there with the link's identity fingerprint kept here; nothing set up until it matches.
    if (remote) {
        dialog->setState(ContactLinkDialog::State::Checking);
        sessions_->lookup().findForLink(link->username, resolved.alias, link->identityFp, link->serverFp);
        return;
    }

    // Then the person, by name, and their identity as the server shows it.
    if (link->username.compare(session_->user().username(), Qt::CaseInsensitive) == 0) return conclude(ContactLinkDialog::State::OwnLink);
    const quint64 userId = userIdOf(link->username);
    if (!userId) return conclude(ContactLinkDialog::State::NoSuchUser);

    link_->userId = userId;
    dialog->setState(ContactLinkDialog::State::Checking, members_ ? members_->avatarOf(userId) : QString());
    checks_.insert(QString::number(userId), Check::Link);
    sessions_->trust().fetchIdentity(QString::number(userId));
}

void FirstContactController::openQueued() {
    if (queuedLink_.isEmpty() || !ready()) return;
    const QString queued = std::exchange(queuedLink_, QString());
    openLink(queued);
}

void FirstContactController::onIdentityFetched(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    const auto it = checks_.constFind(peerKey);
    if (it == checks_.constEnd()) return;
    const Check check = *it;
    checks_.erase(it);

    if (check == Check::Held) {
        showHeldWords(peerKey, dhPublicKey, signPublicKey);
        return;
    }
    if (link_ && link_->userId && QString::number(link_->userId) == peerKey) finishLink(dhPublicKey, signPublicKey);
}

void FirstContactController::onIdentityFailed(const QString& peerKey) {
    const auto it = checks_.constFind(peerKey);
    if (it == checks_.constEnd()) return;
    const Check check = *it;
    checks_.erase(it);

    if (check == Check::Held) {
        prompts_->warn(text("messageBox.heldIdentityFailed.title"), text("messageBox.heldIdentityFailed.body").arg(dmnames::onServer(peerKey, members_)));
        return;
    }
    if (!link_ || !link_->userId || QString::number(link_->userId) != peerKey) return;
    if (link_->dialog) link_->dialog->setState(ContactLinkDialog::State::Failed);
    link_.reset();
    emit linkChecked(static_cast<int>(ContactLinkDialog::State::Failed));
}

void FirstContactController::finishLink(const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    const PendingLink pending = *link_;
    link_.reset();

    // Closed meanwhile: nothing is pinned, nothing sent.
    if (!pending.dialog) return;

    // Another key than the link's: someone may be in between. Nothing is pinned or sent.
    if (!contact::identityMatches(pending.link.identityFp, dhPublicKey, signPublicKey)) {
        qWarning() << "Contact link: the server shows another key for" << pending.userId << "than the link holds";
        pending.dialog->setState(ContactLinkDialog::State::KeyMismatch);
        emit linkChecked(static_cast<int>(ContactLinkDialog::State::KeyMismatch));
        return;
    }

    finishMatched(pending, QString::number(pending.userId), dhPublicKey, signPublicKey);
}

void FirstContactController::onRemoteLinkChecked(const QString& name, const QString& alias, int outcome, const QString& peer,
                                                 const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    // Only the link being opened: the same person on the same server.
    if (!link_ || !link_->remote || link_->alias != alias || link_->link.username.compare(name, Qt::CaseInsensitive) != 0) return;
    const PendingLink pending = *link_;
    link_.reset();
    if (!pending.dialog) return;

    using contact::RemoteLinkOutcome;
    ContactLinkDialog::State state = ContactLinkDialog::State::Failed;
    switch (static_cast<RemoteLinkOutcome>(outcome)) {
        case RemoteLinkOutcome::Match:
            finishMatched(pending, peer, dhPublicKey, signPublicKey);
            return;
        case RemoteLinkOutcome::KeyMismatch:
            // Another key than the link's: someone may be in between. Nothing pinned, nothing sent.
            qWarning() << "Contact link: the keys" << alias << "hands out for this person differ from the link's";
            state = ContactLinkDialog::State::KeyMismatch;
            break;
        case RemoteLinkOutcome::NoKeys: state = ContactLinkDialog::State::NoKeys; break;
        case RemoteLinkOutcome::Failed: state = ContactLinkDialog::State::Failed; break;
    }
    pending.dialog->setState(state);
    emit linkChecked(static_cast<int>(state));
}

void FirstContactController::finishMatched(const PendingLink& pending, const QString& peer, const QByteArray& dhPublicKey,
                                           const QByteArray& signPublicKey) {
    const QString peerKey = peer;
    const QString account = session_->dmAccountId();
    const QString own = QString::number(session_->user().userId());
    const bool remote = network::peer::isRemote(peerKey);
    const QString linkServer = QString::fromLatin1(pending.link.serverFp.toHex());
    const QString avatar = !remote && members_ ? members_->avatarOf(peerKey.toULongLong()) : QString();
    if (peerKey.isEmpty() || account.isEmpty()) {
        pending.dialog->setState(ContactLinkDialog::State::Failed);
        return;
    }
    const bool exists = dmconv::exists(account, peerKey, own);
    const bool held = FirstContactStore::instance().heldFrom(peerKey).has_value();

    // A key saved for them already that is not this one: a link never replaces it. Nothing pinned, accepted or
    // sent; the user compares safety words to find out which is theirs.
    const auto before = network::DmPeerIdentityStore::load(account, peerKey, session_->dmMasterKey());
    const bool sameKey = before.isValid() && before.dhPublicKey == dhPublicKey && before.signPublicKey == signPublicKey;
    const contact::LinkPin pin = contact::linkPin(before.isValid(), sameKey, before.isValid() && before.verified);
    if (pin == contact::LinkPin::SavedKeyDiffers) {
        qWarning() << "Contact link: the key saved for" << peerKey << "differs from the link's; nothing changed";
        pending.dialog->setState(ContactLinkDialog::State::SavedKeyDiffers);
        emit linkChecked(static_cast<int>(ContactLinkDialog::State::SavedKeyDiffers));
        return;
    }

    // Talking already, or their request held: verified at once (unless verified already, by whatever means), the
    // request accepted, the conversation opened.
    if (exists || held) {
        const bool wasVerified = pin == contact::LinkPin::AlreadyVerified;
        if (!wasVerified && !sessions_->trust().pinVerified(peerKey, dhPublicKey, signPublicKey, QStringLiteral("link"))) {
            pending.dialog->setState(ContactLinkDialog::State::Failed);
            return;
        }
        // The link's server part beside the pin: a later key of their server is not the one it vouched for.
        if (remote && !wasVerified) rememberLinkServer(peerKey, linkServer);
        if (held) sessions_->acceptHeld(peerKey);
        if (exists && !wasVerified) messages_->events().recordKept(peerKey, DmEventLog::Event::VerifiedByLink, true);
        pending.dialog->accept();
        if (exists) conversations_->switchToDmConversation(peerKey);
        emit linkChecked(static_cast<int>(ContactLinkDialog::State::Match));
        return;
    }

    // A first conversation: asked first, then verified from the first message. On a linked server it opens as a
    // found lookup's does, pinned already, and its first message goes with the request.
    pending.dialog->setState(ContactLinkDialog::State::Match, avatar);
    const QString linkText = pending.link.text();
    connect(pending.dialog, &ContactLinkDialog::sendRequested, this,
            [this, peerKey, dhPublicKey, signPublicKey, remote, linkServer, account, linkText] {
        if (!ready() || session_->dmAccountId() != account) return;
        if (!remote) {
            if (!sessions_->trust().pinVerified(peerKey, dhPublicKey, signPublicKey, QStringLiteral("link"))) return;
            sessions_->outgoing().startDmRequest(peerKey, false);
            return;
        }

        // On a linked server: the conversation first, from the keys the check kept; pinned verified only once it is
        // open, so a pin never stays without one. Keys gone meanwhile (another link, a reconnect): checked again.
        if (!sessions_->lookup().openFromLink(peerKey)) {
            QMetaObject::invokeMethod(this, [this, linkText] { openLink(linkText); }, Qt::QueuedConnection);
            return;
        }
        const bool opened = sessions_->outgoing().awaitingFirst(peerKey)
                         || dmconv::exists(account, peerKey, QString::number(session_->user().userId()));
        if (!opened) return;
        if (!sessions_->trust().pinVerified(peerKey, dhPublicKey, signPublicKey, QStringLiteral("link"))) return;
        rememberLinkServer(peerKey, linkServer);
    });
    emit linkChecked(static_cast<int>(ContactLinkDialog::State::Match));
}

// --- Held requests -----------------------------------------------------------------------

void FirstContactController::verifyHeld(const QString& peerKey) {
    if (!ready() || !FirstContactStore::instance().heldFrom(peerKey)) return;

    // The words come from the request's identity, as the server signs it now.
    checks_.insert(peerKey, Check::Held);
    sessions_->trust().fetchIdentity(peerKey);
}

void FirstContactController::showHeldWords(const QString& peerKey, const QByteArray& dhPublicKey, const QByteArray& signPublicKey) {
    if (!page_ || !FirstContactStore::instance().heldFrom(peerKey)) return;
    const QString number = sessions_->trust().safetyNumberWith(peerKey, dhPublicKey, signPublicKey);
    if (number.isEmpty()) return;

    auto* dialog = new SafetyNumberDialog(dmnames::onServer(peerKey, members_), number, false, 0, SafetyNumberDialog::Purpose::HeldRequest);

    // They match: the keys compared are pinned, verified, and the request accepted.
    const QString account = session_->dmAccountId();
    connect(dialog, &QDialog::accepted, this, [this, dialog, peerKey, dhPublicKey, signPublicKey, account] {
        if (!dialog->verified() || session_->dmAccountId() != account) return;
        if (!sessions_->trust().pinVerified(peerKey, dhPublicKey, signPublicKey, QStringLiteral("words"))) return;
        sessions_->acceptHeld(peerKey);
    });
    ui::Overlay::open(dialog, page_->window(), popUpOptions());
}

// --- The open conversation ------------------------------------------------------------------

void FirstContactController::refresh() {
    if (!page_) return;

    // How the open conversation's keys stand, from its row: pinned once it is active, verified or not.
    const QString peer = session_->currentDmPeerId();
    const bool remote = network::peer::isRemote(peer);
    ChannelBar::Verification state = ChannelBar::Verification::Hidden;
    bool banner = false;
    if (!peer.isEmpty() && ready()) {
        DmConversationsModel* model = conversations_->model();
        for (int row = 0; row < model->rowCount(); ++row) {
            const QStandardItem* item = model->item(row);
            if (item->data(DmConversationsModel::PeerUserIdRole).toString() != peer) continue;
            if (item->data(DmConversationsModel::SessionStateRole).toInt() != static_cast<int>(DmConversationsModel::SessionState::Active)) break;

            const bool verified = item->data(DmConversationsModel::VerifiedRole).toBool();
            state = verified ? ChannelBar::Verification::Verified : ChannelBar::Verification::NotVerified;
            banner = !verified && !FirstContactStore::instance().hintDismissed(peer);

            // A linked server's person: the header carries "Carried by …" instead of the chip,
            // and the stronger nudge stays until the words are compared (no cross).
            if (remote) {
                state = ChannelBar::Verification::Hidden;
                banner = !verified;
            }
            break;
        }
    }

    page_->channelBar()->setVerification(state);
    page_->setFirstContactShown(banner, peer.isEmpty() ? QString() : dmnames::onServer(peer, members_), remote);
}

}
