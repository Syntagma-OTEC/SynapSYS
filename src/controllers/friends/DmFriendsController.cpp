/**
 * @file DmFriendsController.cpp
 * @brief Implementation of DmFriendsController.h.
 * @author SashexSRB
 */

#include "DmFriendsController.h"

#include "src/controllers/dm/DmConversations.h"
#include "src/controllers/dm/DmMessageController.h"
#include "src/controllers/dm/DmSessionController.h"
#include "src/controllers/dm/DmWire.h"
#include "src/controllers/dm/PlexusUi.h"
#include "src/network/BlockedUsers.h"
#include "src/network/ContactLink.h"
#include "src/network/DmPeerIdentityStore.h"
#include "src/network/LocalVault.h"
#include "src/network/PeerRef.h"
#include "src/network/PlexusPeersStore.h"
#include "src/session/ClientSession.h"
#include "src/ui/components/models/UsersTreeModel.h"
#include "src/utils/DmControl.h"
#include "src/shared/UsernamePolicy.h"

#include <sodium.h>

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QTimer>

namespace synapsys::controller {

namespace {
    using friends::Entry;
    using friends::FriendsStore;
    using friends::State;

    using friends::PresencePacer;

    /** @brief Roster changes come in bursts on a busy server: the list is told at most this often for them. */
    constexpr int kRosterCoalesceMs = 400;

    /** @brief The error word of a server's or a client's refusal of a friend request's setup. */
    QString wordOf(const QString& error) {
        if (error == QLatin1String("PENDING")) return QStringLiteral("pending");
        if (error == QLatin1String("KEY_MISMATCH")) return QStringLiteral("key-mismatch");
        if (error == QLatin1String("RATE_LIMITED")) return QStringLiteral("rate-limited");
        if (error == QLatin1String("NO_PREKEY_BUNDLE") || error == QLatin1String("USER_NOT_FOUND")
            || error == QLatin1String("NOT_FOUND"))
            return QStringLiteral("not-found");
        if (error == QLatin1String("BLOCKED") || error == QLatin1String("BLOCKED_BY")) return QStringLiteral("blocked");
        return QStringLiteral("failed");
    }

    QString wordOf(dmwire::Lookup::Status status) {
        switch (status) {
            case dmwire::Lookup::Status::NotLinked:    return QStringLiteral("not-linked");
            case dmwire::Lookup::Status::NotSupported: return QStringLiteral("no-friends");
            case dmwire::Lookup::Status::Unreachable:  return QStringLiteral("unreachable");
            case dmwire::Lookup::Status::RateLimited:  return QStringLiteral("rate-limited");
            case dmwire::Lookup::Status::LogForked:    return QStringLiteral("key-held");
            default:                                   return QStringLiteral("failed");
        }
    }
}

DmFriendsController::DmFriendsController(session::ClientSession* session, DmSessionController* sessions,
                                         DmMessageController* messages, UsersTreeModel* members, QObject* parent)
    : FriendsController(parent), session_(session), sessions_(sessions), messages_(messages), members_(members) {
    soon_ = new QTimer(this);
    soon_->setSingleShot(true);
    soon_->setInterval(50);
    connect(soon_, &QTimer::timeout, this, &FriendsController::changed);

    refresh_ = new QTimer(this);
    refresh_->setInterval(static_cast<int>(friends::PresenceBook::kRefreshMs));
    connect(refresh_, &QTimer::timeout, this, [this] { onOwnPresence(true); });

    roster_ = new QTimer(this);
    roster_->setSingleShot(true);
    roster_->setInterval(kRosterCoalesceMs);
    connect(roster_, &QTimer::timeout, this, &DmFriendsController::changedSoon);

    pace_ = new QTimer(this);
    pace_->setSingleShot(true);
    connect(pace_, &QTimer::timeout, this, &DmFriendsController::pumpPresence);

    ownExpiry_ = new QTimer(this);
    ownExpiry_->setSingleShot(true);
    connect(ownExpiry_, &QTimer::timeout, this, [this] { reElect(); });

    expiry_ = new QTimer(this);
    expiry_->setSingleShot(true);
    connect(expiry_, &QTimer::timeout, this, [this] {
        changedSoon();
        const qint64 next = presence_.nextChange(nowMs());
        if (next > 0) expiry_->start(static_cast<int>(std::clamp<qint64>(next - nowMs() + 50, 50, 24LL * 3600 * 1000)));
    });
}

DmFriendsController::~DmFriendsController() = default;

qint64 DmFriendsController::nowMs() {
    return QDateTime::currentMSecsSinceEpoch();
}

void DmFriendsController::connectSignals() {
    if (sessions_) {
        connect(sessions_, &DmSessionController::friendFirstReady, this, &DmFriendsController::sendRequestTo);
        connect(sessions_, &DmSessionController::friendFirstFailed, this, [this](const QString& peer, const QString& error) {
            const QString key = keyOfPeer(peer);
            const auto e = store_.get(key);
            if (error != QLatin1String("PENDING") && e && e->state == State::Outgoing && store_.remove(key, nowMs()) == FriendsStore::Result::Ok)
                changedHere();
            finishAdd(peer, wordOf(error));
        });
        connect(sessions_, &DmSessionController::friendLookupDone, this,
                [this](const QString& name, const QString& alias, const QString& peer, int status) {
            const auto server = network::PlexusPeersStore::instance().byAlias(alias);
            const QString lookupKey = (server ? server->tag : QString()) + QLatin1Char('/') + name.toLower();
            const QString who = adds_.take(lookupKey);
            const QByteArray pin = linkPins_.take(lookupKey);

            // A contact link's keys were not the ones found: nothing was pinned or set up (17h review M1).
            if (status == DmSessionController::kFriendKeyMismatch) {
                if (!who.isEmpty()) emit requestDone(who, QStringLiteral("key-mismatch"));
                return;
            }
            const auto st = static_cast<dmwire::Lookup::Status>(status);

            // Nobody by that name there: kept as a request out, as the client never tells (17g-2a decision 12).
            if (st == dmwire::Lookup::Status::NotFound && server && utils::isValidUsername(name)) {
                const FriendsStore::Result r = store_.addOutgoing(server->fingerprint, QLatin1Char('@') + name.toLower(), name,
                                                                  server->alias, nowMs());
                if (r == FriendsStore::Result::Ok) changedHere();
                if (!who.isEmpty())
                    emit requestDone(who, r == FriendsStore::Result::TooManyOutgoing ? QStringLiteral("limit-pending") : QString());
                return;
            }
            if (st != dmwire::Lookup::Status::Found || peer.isEmpty()) {
                if (!who.isEmpty()) emit requestDone(who, wordOf(st));
                return;
            }

            const std::optional<Who> w = whoOfPeer(peer);
            if (!w) {
                if (!who.isEmpty()) emit requestDone(who, QStringLiteral("failed"));
                return;
            }
            const QString key = w->fp + QLatin1Char('/') + w->userId;
            if (network::BlockedUsers::instance().contains(peer)) {
                if (!who.isEmpty()) emit requestDone(who, QStringLiteral("blocked"));
                return;
            }
            const auto e = store_.get(key);
            const bool talking = sessions_->conversationAgreed(peer);
            if (e && e->state == State::Friend && talking) {
                if (!who.isEmpty()) emit requestDone(who, QStringLiteral("already"));
                return;
            }
            if (e && e->state == State::Incoming) {
                accept(w->fp, w->userId);
                if (!who.isEmpty()) emit requestDone(who, QString());
                return;
            }
            if (!e || e->state != State::Friend) {
                const FriendsStore::Result r = store_.addOutgoing(w->fp, w->userId, w->username, w->alias, nowMs());
                if (r == FriendsStore::Result::TooManyOutgoing) {
                    if (!who.isEmpty()) emit requestDone(who, QStringLiteral("limit-pending"));
                    return;
                }
                if (r == FriendsStore::Result::Ok) changedHere();
            }
            if (!who.isEmpty()) adds_.insert(peer, who);
            if (!pin.isEmpty()) linkPins_.insert(peer, pin);
            sendRequestTo(peer);
        });
        connect(sessions_, &DmSessionController::friendRequestHeld, this, &DmFriendsController::onFriendRequestHeld);
        connect(sessions_, &DmSessionController::heldRequestGone, this, &DmFriendsController::onHeldGone);
        connect(sessions_, &DmSessionController::conversationVerifiedChanged, this, [this](const QString& peer, bool verified) {
            if (verified) verified_.insert(peer);
            else verified_.remove(peer);
            const QString key = keyOfPeer(peer);
            if (key.isEmpty() || !store_.isFriend(key)) return;

            // Shown as the pinned keys say; the record only ever learns that they were compared.
            if (verified && store_.setVerified(key, true, nowMs()) == FriendsStore::Result::Ok) changedHere();
            else changedSoon();
        });
    }
    if (messages_) {
        connect(messages_, &DmMessageController::friendMarkerReceived, this, &DmFriendsController::onFriendMarker);
        connect(messages_, &DmMessageController::presenceReceived, this,
                [this](const QString& peer, const QString& device, const QString& state, qint64 untilMs, qint64) {
            onPresence(peer, device, state, untilMs);
        });
    }
    if (messages_) {
        connect(messages_, &DmMessageController::ownPresenceSeen, this,
                [this](const QString& device, const QString& state, qint64 untilMs) { onOwnPresenceSeen(device, state, untilMs); });
    }
    if (members_) {
        // Presence changes here come one after another on a busy server: told in one go, not each.
        connect(members_, &UsersTreeModel::membersChanged, this, [this] { if (!roster_->isActive()) roster_->start(); });
        connect(members_, &UsersTreeModel::treeRebuilt, this, [this] { changedSoon(); });
    }

    // Block also ends the friendship (anywhere it was blocked from), and drops a request of theirs.
    connect(&network::BlockedUsers::instance(), &network::BlockedUsers::changed, this, [this](const QString& peer) {
        if (!network::BlockedUsers::instance().contains(peer)) return;
        const QString key = keyOfPeer(peer);
        const auto e = key.isEmpty() ? std::nullopt : store_.get(key);
        // Nothing more goes to them, not even an offline (17h review M2).
        pacer_.drop(peer);
        sentState_.remove(peer);
        if (!e || e->state == State::Removed) return;
        if (e->state == State::Incoming && sessions_) sessions_->dropHeldQuietly(peer);
        if (store_.remove(key, nowMs()) == FriendsStore::Result::Ok) {
            presence_.forget(key);
            changedHere();
        }
    });
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::serversChanged, this, [this] { changedSoon(); });
    connect(&network::PlexusPeersStore::instance(), &network::PlexusPeersStore::namesChanged, this, [this] { changedSoon(); });
    connect(session_, &session::ClientSession::presenceChanged, this, [this] {
        refresher_ = ownDevices_.refresher(session_->dmDeviceId(), ownState(), nowMs());
        onOwnPresence(false);
    });
}

// --- The record ---------------------------------------------------------------------------------------------

void DmFriendsController::open() {
    const QString account = session_->dmAccountId();
    if (account.isEmpty() || session_->dmMasterKey().isEmpty()) return;
    if (account != account_) close();
    account_ = account;
    store_.clear();

    const QString path = network::LocalVault::accountFile(QStringLiteral("friends_"), account_);
    if (!path.isEmpty() && QFile::exists(path)) {
        try {
            const QJsonObject envelope = network::LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? network::LocalVault::open(session_->dmMasterKey(), envelope) : QByteArray();
            const QJsonObject record = QJsonDocument::fromJson(plain).object();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
            if (!store_.load(record)) qWarning() << "Friends: the saved list is not one; starting empty";
        } catch (const std::exception& e) {
            qWarning() << "Friends: could not open the saved list:" << e.what();
        }
    }
    verified_ = network::DmPeerIdentityStore::verifiedPeers(account_, session_->dmMasterKey());
    refresher_ = true;
    refresh_->start();
    emit changed();
    emit onlyFriendsChanged(store_.onlyFriends());
    onOwnPresence(true);
}

void DmFriendsController::close() {
    if (!account_.isEmpty()) sendOffline();
    account_.clear();
    store_.clear();
    presence_.clear();
    adds_.clear();
    linkPins_.clear();
    gone_.clear();
    sentState_.clear();
    verified_.clear();
    pacer_.clear();
    ownDevices_.clear();
    refresh_->stop();
    expiry_->stop();
    pace_->stop();
    ownExpiry_->stop();
    roster_->stop();
    emit changed();
}

void DmFriendsController::save() const {
    if (account_.isEmpty() || session_->dmAccountId() != account_ || session_->dmMasterKey().isEmpty()) return;

    // A lost save costs a change the sync log still has; not fatal.
    try {
        QByteArray plain = QJsonDocument(store_.toJson()).toJson(QJsonDocument::Compact);
        const QJsonObject envelope = network::LocalVault::seal(session_->dmMasterKey(), plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        network::LocalVault::writeJsonAtomically(network::LocalVault::accountFile(QStringLiteral("friends_"), account_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "Friends: could not save the list:" << e.what();
    }
}

void DmFriendsController::changedHere() {
    save();
    emit recordChanged();
    changedSoon();
}

void DmFriendsController::changedSoon() {
    soon_->start();
}

QJsonObject DmFriendsController::record() const {
    if (account_.isEmpty()) return {};
    return store_.toJson();
}

bool DmFriendsController::applyRecord(const QJsonValue& value) {
    if (account_.isEmpty() || !value.isObject()) return false;
    const bool wasOnly = store_.onlyFriends();

    // Those this device shares its status with now: one that stops (sharing turned off, or removed, on another device)
    // hears offline from here too, rather than this device's last word for up to 25 minutes (17h review L4).
    QHash<QString, QString> sharedWith;
    for (const Entry& e : store_.entries())
        if (e.state == State::Friend && e.shareMyStatus && !e.fp.isEmpty()) sharedWith.insert(e.key(), peerOf(e.fp, e.userId));

    if (store_.merge(value.toObject())) {
        save();

        // What this device held and the other did not goes back to the log merged (the same on every device).
        emit recordChanged();
        changedSoon();
        if (store_.onlyFriends() != wasOnly) emit onlyFriendsChanged(store_.onlyFriends());
        for (auto it = sharedWith.constBegin(); it != sharedWith.constEnd(); ++it) {
            const auto now = store_.get(it.key());
            if (now && now->state == State::Friend && now->shareMyStatus) continue;
            if (!now || now->state != State::Friend) presence_.forget(it.key());
            stopSharingWith(*it);
        }
        onOwnPresence(false);
    }
    return true;
}

// --- Who is who ---------------------------------------------------------------------------------------------

std::optional<DmFriendsController::Who> DmFriendsController::whoOfPeer(const QString& peerKey) const {
    Who w;
    w.peer = peerKey;
    if (network::peer::isUserId(peerKey)) {
        w.userId = peerKey;
        if (members_) w.username = members_->usernameOf(peerKey.toULongLong());
        return w;
    }
    if (!network::peer::isRemote(peerKey) || network::peer::isUnanswered(peerKey)) return std::nullopt;
    const auto server = network::PlexusPeersStore::instance().byTag(network::peer::tagOf(peerKey));
    if (!server) return std::nullopt;
    w.fp = server->fingerprint;
    w.userId = network::peer::userIdOf(peerKey);
    w.username = network::PlexusPeersStore::instance().nameOf(peerKey);
    w.alias = server->alias;
    return w;
}

QString DmFriendsController::keyOfPeer(const QString& peerKey) const {
    const std::optional<Who> w = whoOfPeer(peerKey);
    return w ? w->fp + QLatin1Char('/') + w->userId : QString();
}

QString DmFriendsController::peerOf(const QString& fp, const QString& userId) const {
    if (fp.isEmpty()) return network::peer::isUserId(userId) ? userId : QString();
    if (!network::peer::isUserId(userId)) return {};
    const auto server = network::PlexusPeersStore::instance().byFingerprint(fp);
    return server ? network::peer::remoteKey(server->tag, userId) : QString();
}

bool DmFriendsController::isFriendPeer(const QString& peerKey) const {
    const QString key = keyOfPeer(peerKey);
    return !key.isEmpty() && store_.isFriend(key);
}

bool DmFriendsController::isIncomingPeer(const QString& peerKey) const {
    const QString key = keyOfPeer(peerKey);
    const auto e = key.isEmpty() ? std::nullopt : store_.get(key);
    return e && e->state == State::Incoming;
}

QString DmFriendsController::localIdOf(const QString& username) const {
    if (!members_) return {};
    const model::Roster& roster = members_->members();
    for (auto it = roster.constBegin(); it != roster.constEnd(); ++it)
        if (it->username.compare(username, Qt::CaseInsensitive) == 0) return QString::number(it.key());
    return {};
}

// --- The list as the UI reads it ----------------------------------------------------------------------------

FriendsController::Presence DmFriendsController::presenceOf(const Entry& e) const {
    // This server: the presence it shares already.
    if (e.fp.isEmpty()) {
        if (!members_) return Presence::Unknown;
        const model::Roster& roster = members_->members();
        const auto it = roster.constFind(e.userId.toULongLong());
        if (it == roster.constEnd()) return Presence::Offline;
        switch (UsersTreeModel::statusOf(*it)) {
            case UsersTreeModel::UserStatus::Online:
            case UsersTreeModel::UserStatus::DoNotDisturb: return Presence::Online;
            case UsersTreeModel::UserStatus::Idle:         return Presence::Away;
            default:                                       return Presence::Offline;
        }
    }

    // Another server: only what they share with this account.
    switch (presence_.shown(e.key(), nowMs())) {
        case friends::PresenceBook::Shown::Online:  return Presence::Online;
        case friends::PresenceBook::Shown::Away:    return Presence::Away;
        case friends::PresenceBook::Shown::Offline: return Presence::Offline;
        case friends::PresenceBook::Shown::Unknown: break;
    }
    return Presence::Unknown;
}

FriendsController::Reach DmFriendsController::reachOf(const Entry& e) const {
    if (e.userId.startsWith(QLatin1Char('@'))) return Reach::Ok;

    // This server: an account no longer on the roster is gone (deleted, or ended).
    if (e.fp.isEmpty()) {
        if (!members_ || members_->members().isEmpty()) return Reach::Ok;
        return members_->members().contains(e.userId.toULongLong()) ? Reach::Ok : Reach::Gone;
    }

    const auto& peers = network::PlexusPeersStore::instance();
    const auto server = peers.byFingerprint(e.fp);
    const QString peer = server ? network::peer::remoteKey(server->tag, e.userId) : QString();
    if (!peer.isEmpty() && gone_.contains(peer)) return Reach::Gone;
    if (peers.fetched() && (!server || !server->linked)) return Reach::Unlinked;
    if (server && (server->logForked || peers.superseded(server->tag))) return Reach::KeyHeld;
    return Reach::Ok;
}

FriendsController::Friend DmFriendsController::toFriend(const Entry& e, const QSet<QString>* talking) const {
    Friend f;
    f.fp = e.fp;
    f.userId = e.userId;
    f.nickname = e.nickname;
    f.since = e.since;
    f.shareMyStatus = e.shareMyStatus;

    // Names as their server gives them now, else as kept.
    const QString peer = peerOf(e.fp, e.userId);
    f.username = e.username;
    f.alias = e.alias;
    if (e.fp.isEmpty() && members_) {
        const QString now = members_->usernameOf(e.userId.toULongLong());
        if (!now.isEmpty()) f.username = now;
    } else if (!e.fp.isEmpty()) {
        if (const auto server = network::PlexusPeersStore::instance().byFingerprint(e.fp)) f.alias = server->alias;
        if (!peer.isEmpty()) {
            const QString now = network::PlexusPeersStore::instance().nameOf(peer);
            if (!now.isEmpty()) f.username = now;
        }
    }

    // Verified as the pinned keys say here, where there is a conversation; else as the record says (compared on
    // another device of this account).
    // The conversations here are listed once per list (friends()), not looked up per friend.
    const bool here = !peer.isEmpty() && !account_.isEmpty()
                   && (talking ? talking->contains(peer) : dmconv::exists(account_, peer, QString::number(session_->user().userId())));
    f.verified = here ? verified_.contains(peer) : e.verified;
    f.sharesStatus = !e.fp.isEmpty() && presence_.shares(e.key(), nowMs());
    f.presence = presenceOf(e);
    f.reach = reachOf(e);
    return f;
}

QVector<FriendsController::Friend> DmFriendsController::friends() const {
    QVector<Friend> out;
    if (account_.isEmpty()) return out;

    // One listing of the conversations here (two folder scans), whatever the number of friends.
    const QStringList peers = dmconv::peers(account_, QString::number(session_->user().userId()));
    const QSet<QString> talking(peers.cbegin(), peers.cend());
    for (const Entry& e : store_.entries())
        if (e.state == State::Friend) out.append(toFriend(e, &talking));
    return out;
}

QVector<FriendsController::Pending> DmFriendsController::pending() const {
    QVector<Pending> out;
    for (const Entry& e : store_.entries()) {
        if (e.state != State::Outgoing && e.state != State::Incoming) continue;
        Pending p;
        p.fp = e.fp;
        p.userId = e.userId;
        p.username = e.username;
        p.alias = e.alias;
        if (!e.fp.isEmpty())
            if (const auto server = network::PlexusPeersStore::instance().byFingerprint(e.fp)) p.alias = server->alias;
        p.at = e.since;
        p.incoming = e.state == State::Incoming;
        out.append(p);
    }
    return out;
}

std::optional<FriendsController::Friend> DmFriendsController::friendOf(const QString& fp, const QString& userId) const {
    const auto e = store_.get(fp + QLatin1Char('/') + userId);
    if (!e || e->state != State::Friend) return std::nullopt;
    return toFriend(*e);
}

int DmFriendsController::onlineCount() const {
    int n = 0;
    for (const Entry& e : store_.entries()) {
        if (e.state != State::Friend) continue;
        const Presence p = presenceOf(e);
        n += p == Presence::Online || p == Presence::Away;
    }
    return n;
}

QStringList DmFriendsController::sharedHubs(const QString& fp, const QString& userId) const {
    return hubs_ ? hubs_(fp, userId) : QStringList();
}

bool DmFriendsController::friendsReach(const QString& fp) const {
    if (fp.isEmpty()) return true;
    const auto server = network::PlexusPeersStore::instance().byFingerprint(fp);
    return server && server->linked && server->friends && !server->logForked;
}

// --- Adding -------------------------------------------------------------------------------------------------

void DmFriendsController::finishAdd(const QString& peerOrAddress, const QString& error) {
    const QString who = adds_.take(peerOrAddress);
    linkPins_.remove(peerOrAddress);
    if (!who.isEmpty()) emit requestDone(who, error);
}

void DmFriendsController::addFriend(const QString& who) {
    const QString text = who.trimmed();
    if (account_.isEmpty() || !sessions_ || !messages_) {
        emit requestDone(who, QStringLiteral("offline"));
        return;
    }
    if (text.isEmpty() || text.size() > network::ContactLink::kMaxChars) {
        emit requestDone(who, QStringLiteral("invalid"));
        return;
    }

    // A contact link: its server part says where the person is; the keys found must be the link's.
    if (text.startsWith(QLatin1String("synapsys://"), Qt::CaseInsensitive)) {
        const std::optional<network::ContactLink> link = network::ContactLink::parse(text);
        if (!link) {
            emit requestDone(who, QStringLiteral("invalid"));
            return;
        }
        QList<network::contact::KnownServer> servers;
        for (const auto& s : network::PlexusPeersStore::instance().linked())
            servers.append({ s.fingerprint, s.tag, s.alias, s.linked, s.dm, s.logForked });
        const network::contact::LinkResolution where =
            network::contact::resolveServer(*link, homeKey_ ? homeKey_() : QByteArray(), servers);
        switch (where.route) {
            case network::contact::LinkRoute::Home:
                addLocal(who, link->username, link->identityFp);
                return;
            case network::contact::LinkRoute::Linked:
                addRemote(who, link->username, where.alias, link->identityFp);
                return;
            case network::contact::LinkRoute::NotLinked:
                emit requestDone(who, QStringLiteral("not-linked"));
                return;
        }
        return;
    }

    // name@alias for a linked server's person; a name alone (a leading '@' allowed) for someone here.
    QString name = text.startsWith(QLatin1Char('@')) ? text.mid(1) : text;
    const qsizetype at = name.lastIndexOf(QLatin1Char('@'));
    if (at > 0) {
        const QString alias = name.mid(at + 1).toLower();
        name = name.left(at);
        if (!utils::isValidUsername(name) || !network::peer::isAlias(alias)) {
            emit requestDone(who, QStringLiteral("invalid"));
            return;
        }
        addRemote(who, name, alias, QByteArray());
        return;
    }
    if (!utils::isValidUsername(name)) {
        emit requestDone(who, QStringLiteral("invalid"));
        return;
    }
    addLocal(who, name, QByteArray());
}

void DmFriendsController::addLocal(const QString& who, const QString& username, const QByteArray& linkIdentityFp) {
    if (username.compare(session_->user().username(), Qt::CaseInsensitive) == 0) {
        emit requestDone(who, QStringLiteral("self"));
        return;
    }
    const QString id = localIdOf(username);
    if (id.isEmpty()) {
        emit requestDone(who, QStringLiteral("not-found"));
        return;
    }
    if (network::BlockedUsers::instance().contains(id)) {
        emit requestDone(who, QStringLiteral("blocked"));
        return;
    }

    const QString key = QLatin1Char('/') + id;
    const auto e = store_.get(key);
    if (e && e->state == State::Friend) {
        emit requestDone(who, QStringLiteral("already"));
        return;
    }
    if (e && e->state == State::Outgoing) {
        emit requestDone(who, QStringLiteral("pending"));
        return;
    }

    // They asked first: this is the answer.
    if (e && e->state == State::Incoming) {
        accept(QString(), id);
        emit requestDone(who, QString());
        return;
    }
    if (store_.count(State::Friend) >= friends::kMaxFriends) {
        emit requestDone(who, QStringLiteral("limit"));
        return;
    }
    const FriendsStore::Result r = store_.addOutgoing(QString(), id, members_ ? members_->usernameOf(id.toULongLong()) : username,
                                                      QString(), nowMs());
    if (r == FriendsStore::Result::TooManyOutgoing) {
        emit requestDone(who, QStringLiteral("limit-pending"));
        return;
    }
    changedHere();

    adds_.insert(id, who);
    if (!linkIdentityFp.isEmpty()) linkPins_.insert(id, linkIdentityFp);

    // Talking already: the request goes in the conversation. Else a request carrying it (startFriendRequest()), whose
    // keys are compared with a contact link before anything is pinned.
    if (sessions_->conversationAgreed(id)) sendRequestTo(id);
    else sessions_->startFriendRequest(id, linkIdentityFp);
}

void DmFriendsController::addRemote(const QString& who, const QString& username, const QString& alias,
                                    const QByteArray& linkIdentityFp) {
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    if (!server || !server->linked) {
        emit requestDone(who, QStringLiteral("not-linked"));
        return;
    }
    if (!server->dm || !server->friends) {
        emit requestDone(who, QStringLiteral("no-friends"));
        return;
    }
    if (server->logForked) {
        emit requestDone(who, QStringLiteral("key-held"));
        return;
    }
    if (store_.count(State::Friend) >= friends::kMaxFriends) {
        emit requestDone(who, QStringLiteral("limit"));
        return;
    }
    if (store_.count(State::Outgoing) >= friends::kMaxOutgoing) {
        emit requestDone(who, QStringLiteral("limit-pending"));
        return;
    }

    // Looked up quietly; friendLookupDone says how it went.
    const QString lookupKey = server->tag + QLatin1Char('/') + username.toLower();
    if (adds_.contains(lookupKey)) {
        emit requestDone(who, QStringLiteral("pending"));
        return;
    }
    adds_.insert(lookupKey, who);
    if (!linkIdentityFp.isEmpty()) linkPins_.insert(lookupKey, linkIdentityFp);
    sessions_->lookupRemoteForFriend(username, server->alias, linkIdentityFp);
}

void DmFriendsController::sendRequestTo(const QString& peer) {
    const QString key = keyOfPeer(peer);
    if (key.isEmpty() || !messages_ || !sessions_) {
        finishAdd(peer, QStringLiteral("failed"));
        return;
    }
    const bool talking = sessions_->conversationAgreed(peer);

    // Canceled (or refused) while it was being set up: it does not go, and what was set up for it goes too.
    if (const auto e = store_.get(key); !talking && (!e || (e->state != State::Outgoing && e->state != State::Friend))) {
        if (sessions_->quietRequestTo(peer)) sessions_->cancelRequest(peer);
        finishAdd(peer, QStringLiteral("failed"));
        return;
    }

    // A contact link's keys: the ones pinned for them now must be the link's, or nothing goes (a conversation held
    // already; a new one's were compared before they were pinned).
    if (linkPins_.contains(peer)) {
        const QByteArray pin = linkPins_.take(peer);
        const auto pinned = network::DmPeerIdentityStore::load(account_, peer, session_->dmMasterKey());
        const QByteArray fp = pinned.isValid() ? network::contact::identityFingerprint(pinned.dhPublicKey, pinned.signPublicKey)
                                               : QByteArray();
        if (fp.size() != pin.size() || fp.isEmpty()
            || sodium_memcmp(fp.constData(), pin.constData(), static_cast<size_t>(fp.size())) != 0) {
            qWarning() << "Friends: the keys found are not the contact link's; no request sent";
            if (plexusui::friendCancelWithdraws(sessions_->outgoingRequestHere(peer), sessions_->quietRequestTo(peer)))
                sessions_->cancelRequest(peer);
            if (const auto e = store_.get(key); e && e->state == State::Outgoing && store_.remove(key, nowMs()) == FriendsStore::Result::Ok)
                changedHere();
            finishAdd(peer, QStringLiteral("key-mismatch"));
            return;
        }
        sessions_->markVerified(peer, true, QStringLiteral("link"));
    }

    if (!sendMarker(peer, false)) {
        const auto e = store_.get(key);
        if (e && e->state == State::Outgoing && store_.remove(key, nowMs()) == FriendsStore::Result::Ok) changedHere();
        finishAdd(peer, QStringLiteral("failed"));
        return;
    }
    finishAdd(peer, QString());
}

bool DmFriendsController::sendMarker(const QString& peer, bool accept) {
    return messages_ && messages_->sendFriendMarker(peer, utils::DmControl::encodeFriend(accept));
}

// --- Answering ----------------------------------------------------------------------------------------------

void DmFriendsController::accept(const QString& fp, const QString& userId) {
    const QString key = fp + QLatin1Char('/') + userId;
    const auto e = store_.get(key);
    if (!e || e->state != State::Incoming) return;

    const FriendsStore::Result r = store_.makeFriend(fp, userId, e->username, e->alias, nowMs(), nowMs());
    if (r == FriendsStore::Result::TooManyFriends) {
        emit actionRefused(fp, userId, QStringLiteral("limit"));
        return;
    }
    if (r == FriendsStore::Result::Ok) changedHere();

    const QString peer = peerOf(fp, userId);
    if (peer.isEmpty() || !sessions_) return;

    // Talking already: answered in the conversation, and a request held beside it goes (it never replaces the
    // conversation unasked). Held under the gate: accepting it makes the conversation; its first message (the request)
    // is read then, and answered as a request from a friend is (onFriendMarker()). Neither (held on another device
    // only, or pushed out): asked back, which their side takes as the two requests crossing.
    if (sessions_->conversationAgreed(peer)) {
        sendMarker(peer, true);
        if (DmSessionController::holdsRequestFrom(peer)) sessions_->dropHeldQuietly(peer);
    } else if (DmSessionController::holdsRequestFrom(peer)) {
        sessions_->acceptHeld(peer);
    } else if (fp.isEmpty()) {
        sessions_->startFriendRequest(peer);
    }
    else if (const auto server = network::PlexusPeersStore::instance().byFingerprint(fp); server && !e->username.isEmpty())
        sessions_->lookupRemoteForFriend(e->username, server->alias);
}

void DmFriendsController::ignore(const QString& fp, const QString& userId) {
    const QString key = fp + QLatin1Char('/') + userId;
    const auto e = store_.get(key);
    if (!e || e->state != State::Incoming) return;
    if (store_.remove(key, nowMs()) == FriendsStore::Result::Ok) changedHere();

    // Nothing to them: the held request goes here and on one's other devices.
    const QString peer = peerOf(fp, userId);
    if (!peer.isEmpty() && sessions_) sessions_->dropHeldQuietly(peer);
}

void DmFriendsController::cancelRequest(const QString& fp, const QString& userId) {
    const QString key = fp + QLatin1Char('/') + userId;
    const auto e = store_.get(key);
    if (!e || e->state != State::Outgoing) return;
    if (store_.remove(key, nowMs()) == FriendsStore::Result::Ok) changedHere();

    // A friend request that made no conversation yet is withdrawn on the wire (an END: their devices drop it without a
    // word, and an accept after it finds no request); one sent inside a conversation cannot be taken back, and an
    // answer to it later is not taken (onFriendMarker()).
    const QString peer = peerOf(fp, userId);
    if (peer.isEmpty() || !sessions_) return;
    if (plexusui::friendCancelWithdraws(sessions_->outgoingRequestHere(peer), sessions_->quietRequestTo(peer)))
        sessions_->cancelRequest(peer);
}

void DmFriendsController::remove(const QString& fp, const QString& userId) {
    const QString key = fp + QLatin1Char('/') + userId;
    if (!store_.isFriend(key)) return;
    if (store_.remove(key, nowMs()) != FriendsStore::Result::Ok) return;
    presence_.forget(key);

    // This device's last word to them runs out at once rather than in 25 minutes (17h review L4).
    stopSharingWith(peerOf(fp, userId));
    changedHere();
}

void DmFriendsController::block(const QString& fp, const QString& userId) {
    const QString peer = peerOf(fp, userId);

    // As the DM block does (it asks first); the friendship ends once the block holds (BlockedUsers::changed).
    if (!peer.isEmpty() && block_) {
        block_(peer);
        return;
    }

    // Their server is not known here any more: nothing to block there, the entry goes.
    const QString key = fp + QLatin1Char('/') + userId;
    if (store_.remove(key, nowMs()) == FriendsStore::Result::Ok) changedHere();
}

void DmFriendsController::setNickname(const QString& fp, const QString& userId, const QString& nickname) {
    if (store_.setNickname(fp + QLatin1Char('/') + userId, nickname, nowMs()) == FriendsStore::Result::Ok) changedHere();
}

void DmFriendsController::setShareMyStatus(const QString& fp, const QString& userId, bool share) {
    const FriendsStore::Result r = store_.setShareMyStatus(fp + QLatin1Char('/') + userId, share, nowMs());
    if (r == FriendsStore::Result::TooManySharing) {
        emit actionRefused(fp, userId, QStringLiteral("limit-sharing"));
        return;
    }
    if (r != FriendsStore::Result::Ok) return;
    changedHere();

    // Told soon: the state now, or offline when sharing stops (it runs out by itself after that).
    const QString peer = peerOf(fp, userId);
    if (peer.isEmpty() || network::BlockedUsers::instance().contains(peer)) return;
    if (share) pacer_.queue(peer, ownState());
    else stopSharingWith(peer);
    pumpPresence();
}

void DmFriendsController::setOnlyFriends(bool on) {
    if (account_.isEmpty()) return;
    if (store_.setOnlyFriends(on, nowMs()) != FriendsStore::Result::Ok) return;
    changedHere();
    emit onlyFriendsChanged(on);
}

void DmFriendsController::openConversation(const QString& fp, const QString& userId) {
    const QString peer = peerOf(fp, userId);
    const auto e = store_.get(fp + QLatin1Char('/') + userId);
    if (!peer.isEmpty() && sessions_) sessions_->requestStartDm(peer, e ? e->username : QString());
}

void DmFriendsController::compareSafetyWords(const QString& fp, const QString& userId) {
    const QString peer = peerOf(fp, userId);
    if (!peer.isEmpty() && sessions_) sessions_->openSafetyWords(peer);
}

void DmFriendsController::noteGone(const QString& peerKey) {
    if (!network::peer::isRemote(peerKey)) return;
    gone_.insert(peerKey);
    while (gone_.size() > 2 * friends::kMaxFriends) gone_.erase(gone_.begin());
    changedSoon();
}

// --- What came ----------------------------------------------------------------------------------------------

void DmFriendsController::onFriendMarker(const QString& peer, bool accept, qint64 sentAtMs) {
    if (account_.isEmpty() || network::BlockedUsers::instance().contains(peer)) return;
    const std::optional<Who> w = whoOfPeer(peer);
    if (!w) return;
    const QString key = w->fp + QLatin1Char('/') + w->userId;
    const auto e = store_.get(key);

    // The sender's clock, never ahead of this one.
    const qint64 now = nowMs();
    const qint64 at = sentAtMs > 0 && sentAtMs <= now ? sentAtMs : now;

    if (accept) {
        // Only an answer to a request this account has out: anything else (canceled, never asked) is not taken.
        if (e && e->state == State::Outgoing && store_.makeFriend(w->fp, w->userId, w->username, w->alias, at, now) == FriendsStore::Result::Ok)
            changedHere();
        return;
    }

    // Asked by a friend (again: a new device, or the request a held one carried, read once accepted): answered.
    if (e && e->state == State::Friend) {
        sendMarker(peer, true);
        return;
    }

    // Asked while this account asked them: the two cross, and they are friends. Answered only when they are friends
    // here too (not past the 1,000).
    if (e && e->state == State::Outgoing) {
        const FriendsStore::Result r = store_.makeFriend(w->fp, w->userId, w->username, w->alias, at, now);
        if (r == FriendsStore::Result::Ok) changedHere();
        if (r == FriendsStore::Result::Ok || r == FriendsStore::Result::Unchanged) sendMarker(peer, true);
        else emit actionRefused(w->fp, w->userId, QStringLiteral("limit"));
        return;
    }
    if (store_.addIncoming(w->fp, w->userId, w->username, w->alias, at, now) == FriendsStore::Result::Ok) changedHere();
}

void DmFriendsController::onFriendRequestHeld(const QString& peer, qint64 atMs) {
    if (account_.isEmpty() || !sessions_) return;
    const std::optional<Who> w = whoOfPeer(peer);
    if (!w) return;
    const QString key = w->fp + QLatin1Char('/') + w->userId;
    const auto e = store_.get(key);

    // A friend, or a request out to them: accepted, its request read and answered once the conversation is made. With
    // a conversation here already, answered in it, and the held request goes: it never replaces the conversation
    // unasked (17h review L3). Past the 1,000 friends nothing is answered (L2).
    if (e && (e->state == State::Friend || e->state == State::Outgoing)) {
        if (e->state == State::Outgoing) {
            const FriendsStore::Result r = store_.makeFriend(w->fp, w->userId, w->username, w->alias, atMs, nowMs());
            if (r == FriendsStore::Result::TooManyFriends) {
                emit actionRefused(w->fp, w->userId, QStringLiteral("limit"));
                return;
            }
            if (r == FriendsStore::Result::Ok) changedHere();
        }
        if (sessions_->conversationAgreed(peer)) {
            sendMarker(peer, true);
            sessions_->dropHeldQuietly(peer);
            return;
        }
        sessions_->acceptHeld(peer);
        return;
    }
    if (store_.addIncoming(w->fp, w->userId, w->username, w->alias, atMs > 0 ? atMs : nowMs(), nowMs()) == FriendsStore::Result::Ok)
        changedHere();
}

void DmFriendsController::onHeldGone(const QString& peer) {
    const QString key = keyOfPeer(peer);
    const auto e = key.isEmpty() ? std::nullopt : store_.get(key);
    if (e && e->state == State::Incoming && store_.remove(key, nowMs()) == FriendsStore::Result::Ok) changedHere();
}

// --- Presence -----------------------------------------------------------------------------------------------

void DmFriendsController::onPresence(const QString& peer, const QString& deviceId, const QString& state, qint64 untilMs) {
    if (!network::peer::isRemote(peer)) return;   // this server's people: its own presence shows
    const QString key = keyOfPeer(peer);
    if (key.isEmpty() || !store_.isFriend(key)) return;
    if (!presence_.note(key, deviceId, state, untilMs, nowMs())) return;
    changedSoon();

    // Shown until it runs out: woken then.
    const qint64 next = presence_.nextChange(nowMs());
    if (next > 0) expiry_->start(static_cast<int>(std::clamp<qint64>(next - nowMs() + 50, 50, 24LL * 3600 * 1000)));
}

QString DmFriendsController::ownState() const {
    if (!session_->isAuthenticated()) return QStringLiteral("offline");
    switch (session_->shownPresence()) {
        case model::Presence::Idle:      return QStringLiteral("away");
        case model::Presence::Invisible: return QStringLiteral("offline");
        case model::Presence::Online:
        case model::Presence::DoNotDisturb: break;
    }
    return QStringLiteral("online");
}

void DmFriendsController::onOwnPresence(bool force) {
    if (account_.isEmpty()) return;
    const QString state = ownState();

    // The refresh comes from one device of this account's: the most present (friends show the most present one).
    if (force && !refresher_) return;

    // Queued, not sent: the pacer spreads them out and keeps the account's DM budget for real messages (M3).
    for (const Entry& e : store_.entries()) {
        if (e.state != State::Friend || !e.shareMyStatus || e.fp.isEmpty()) continue;
        const QString peer = peerOf(e.fp, e.userId);
        if (peer.isEmpty() || network::BlockedUsers::instance().contains(peer)) continue;
        const QString last = pacer_.queued(peer).value_or(sentState_.value(peer));
        if (!force && last == state) continue;
        if (force && state == QLatin1String("offline") && last == state) continue;
        pacer_.queue(peer, state);
    }
    pumpPresence();
}

void DmFriendsController::stopSharingWith(const QString& peer) {
    if (peer.isEmpty() || network::BlockedUsers::instance().contains(peer)) {
        pacer_.drop(peer);
        sentState_.remove(peer);
        return;
    }

    // Only when this device told them it was there; the last word then is offline.
    const QString last = pacer_.queued(peer).value_or(sentState_.value(peer));
    if (last.isEmpty() || last == QLatin1String("offline")) {
        pacer_.drop(peer);
        return;
    }
    pacer_.queue(peer, QStringLiteral("offline"));
    pumpPresence();
}

void DmFriendsController::pumpPresence() {
    if (account_.isEmpty()) return;
    const qint64 now = nowMs();
    const int others = messages_ ? messages_->sentWithin(now, PresencePacer::kWindowMs) : 0;
    while (const std::optional<PresencePacer::Send> next = pacer_.take(now, others)) {
        // Still one to tell: a friend this device shares with, or offline to one it stopped sharing with.
        const QString key = keyOfPeer(next->peer);
        const auto e = key.isEmpty() ? std::nullopt : store_.get(key);
        const bool sharing = e && e->state == State::Friend && e->shareMyStatus;
        if (sharing || next->state == QLatin1String("offline")) sendPresenceTo(next->peer, next->state);
    }

    const qint64 due = pacer_.nextDue(now, others);
    if (due > 0) pace_->start(static_cast<int>(std::clamp<qint64>(due - now, 20, PresencePacer::kWindowMs)));
}

void DmFriendsController::onOwnPresenceSeen(const QString& deviceId, const QString& state, qint64 untilMs) {
    if (account_.isEmpty() || deviceId == session_->dmDeviceId()) return;
    ownDevices_.note(deviceId, state, untilMs, nowMs());
    reElect();
}

void DmFriendsController::reElect() {
    if (account_.isEmpty()) return;
    const qint64 now = nowMs();
    const bool was = refresher_;
    refresher_ = ownDevices_.refresher(session_->dmDeviceId(), ownState(), now);

    // This device's turn now (the other went away, or its word ran out): its state goes out at once, since what it
    // last sent may have run out at the friends'.
    if (refresher_ && !was) onOwnPresence(true);

    const qint64 next = ownDevices_.nextExpiry(now);
    if (next > 0) ownExpiry_->start(static_cast<int>(std::clamp<qint64>(next - now + 50, 50, friends::PresenceBook::kValidMs)));
}

void DmFriendsController::sendPresenceTo(const QString& peer, const QString& state) {
    if (account_.isEmpty() || !messages_ || !sessions_ || !network::peer::isRemote(peer)) return;
    if (network::BlockedUsers::instance().contains(peer)) return;

    // Only inside an agreed conversation: a friend has one, and presence never starts one nor rides a request.
    if (!sessions_->conversationAgreed(peer)) return;
    messages_->sendFriendMarker(peer, utils::DmControl::encodePresence(state, nowMs() + friends::PresenceBook::kValidMs));
    sentState_.insert(peer, state);
}

void DmFriendsController::sendOffline() {
    if (account_.isEmpty()) return;

    // What waited is superseded. Another device of this account's as present as this one: friends see that one, and
    // this one's offline changes nothing they see.
    pacer_.clear();
    pace_->stop();
    const qint64 now = nowMs();
    if (ownDevices_.covered(session_->dmDeviceId(), ownState(), now)) return;

    // At once (the connection is about to end), within what the window still allows: the rest run out by themselves.
    int room = pacer_.room(now, messages_ ? messages_->sentWithin(now, PresencePacer::kWindowMs) : 0);
    for (const Entry& e : store_.entries()) {
        if (room <= 0) break;
        if (e.state != State::Friend || !e.shareMyStatus || e.fp.isEmpty()) continue;
        const QString peer = peerOf(e.fp, e.userId);
        if (peer.isEmpty() || sentState_.value(peer, QStringLiteral("offline")) == QLatin1String("offline")) continue;
        sendPresenceTo(peer, QStringLiteral("offline"));
        pacer_.noteSent(now);
        --room;
    }
}

}
