#include "ClientSession.h"

#include <QDateTime>

#include <sodium.h>

namespace synapsys::session {

namespace {

// Best-effort: QByteArray is implicitly shared, so this only clears the bytes
// when this instance holds the sole reference. Not a security guarantee.
void scrub(QByteArray& buffer) {
    if (!buffer.isEmpty()) {
        buffer.detach();   // ensure we are zeroing our own copy, not a shared one
        sodium_memzero(buffer.data(), static_cast<size_t>(buffer.size()));
    }
    buffer.clear();
}

} // namespace

void DmIdentity::clear() {
    scrub(dhPublicKey);
    scrub(dhPrivateKey);
    scrub(signPublicKey);
    scrub(signPrivateKey);
}

ClientSession::ClientSession(QObject* parent)
    : QObject(parent) {}

void ClientSession::setUser(const model::User& user) {
    const bool rolesMoved = user.roles() != user_.roles();
    user_          = user;
    authenticated_ = true;
    emit userChanged(user_);
    if (rolesMoved) emit permissionsChanged();
}

void ClientSession::setRoles(const QVector<model::RoleDef>& roles) {
    roles_ = roles;
    emit rolesChanged();
    emit permissionsChanged();
}

std::optional<model::RoleDef> ClientSession::role(quint64 id) const {
    for (const model::RoleDef& r : roles_)
        if (r.id == id) return r;
    return std::nullopt;
}

quint64 ClientSession::serverPermissions() const {
    // As the server decides them: a time-out leaves reading only. The tree's
    // channel permissions already come that way.
    return model::restricted(model::serverPermissions(roles_, user_.roles(), isOwner()), isOwner(), isTimedOut(), false);
}

qint64 ClientSession::timedOutUntil() const {
    return timedOutUntil_ > QDateTime::currentMSecsSinceEpoch() ? timedOutUntil_ : 0;
}

void ClientSession::setTimedOutUntil(qint64 untilMs) {
    if (timedOutUntil_ == untilMs) return;
    timedOutUntil_ = untilMs;
    emit permissionsChanged();
}

void ClientSession::setChannelPermissions(const QHash<quint64, quint64>& permissions,
                                          const QHash<QString, QVector<model::Overwrite>>& overwrites,
                                          const QSet<quint64>& ownSets, const QHash<quint64, quint64>& categories) {
    channelPermissions_ = permissions;
    overwrites_ = overwrites;
    ownSets_ = ownSets;
    channelCategories_ = categories;
    emit permissionsChanged();
}

ClientSession::PlaceTurn::~PlaceTurn() {
    if (--s->placeDepth_ != 0) return;
    const model::Place now = s->currentPlace();
    if (now == s->lastPlace_) return;
    s->lastPlace_ = now;
    emit s->placeChanged(now);
}

model::Place ClientSession::currentPlace() const {
    if (!currentNotebookId_.isEmpty()) return model::Place::notebook(currentNotebookId_);
    if (myCalendarOpen_) return {};
    if (currentHubChannel_.isValid()) return currentHubChannel_;
    if (!currentDmPeerId_.isEmpty()) return model::Place::dm(currentDmPeerId_);
    if (currentChannelId_ != 0) return model::Place::channel(currentChannelId_);
    return {};
}

void ClientSession::setCurrentHubChannel(const QString& hubKey, const QString& channelId) {
    const PlaceTurn turn(this);
    const model::Place place = model::Place::hubChannel(hubKey, channelId);
    if (place.isValid()) {
        setCurrentNotebookId(QString());
        setMyCalendarOpen(false);
    }
    currentHubChannel_ = place.isValid() ? place : model::Place();
}

void ClientSession::setCurrentChannelId(quint64 channelId) {
    const PlaceTurn turn(this);
    if (channelId != 0) {
        setCurrentNotebookId(QString());
        setMyCalendarOpen(false);
        currentHubChannel_ = {};
    }
    if (currentChannelId_ == channelId) return;
    currentChannelId_ = channelId;
    emit currentChannelChanged(currentChannelId_);
}

void ClientSession::setCurrentNotebookId(const QString& notebookId) {
    const PlaceTurn turn(this);
    if (!notebookId.isEmpty()) setMyCalendarOpen(false);
    if (currentNotebookId_ == notebookId) return;
    currentNotebookId_ = notebookId;
    emit currentNotebookChanged(currentNotebookId_);
}

void ClientSession::setMyCalendarOpen(bool open) {
    const PlaceTurn turn(this);
    if (open) setCurrentNotebookId(QString());
    if (myCalendarOpen_ == open) return;
    myCalendarOpen_ = open;
    emit myCalendarOpenChanged(open);
}

void ClientSession::clearPlace() {
    const PlaceTurn turn(this);
    setCurrentChannelId(0);
    setCurrentDmPeerId(QString());
    setCurrentNotebookId(QString());
    setMyCalendarOpen(false);
}

void ClientSession::setCurrentDmPeerId(const QString& peerUserId) {
    const PlaceTurn turn(this);
    if (!peerUserId.isEmpty()) {
        setCurrentNotebookId(QString());
        setMyCalendarOpen(false);
        currentHubChannel_ = {};
    }
    if (currentDmPeerId_ == peerUserId) return;
    currentDmPeerId_ = peerUserId;
    emit currentDmPeerChanged(currentDmPeerId_);
}

void ClientSession::setDmIdentity(const QString& accountId,
                                  const QByteArray& masterKey,
                                  const DmIdentity& identity) {
    dmAccountId_ = accountId;
    dmMasterKey_ = masterKey;
    dmIdentity_  = identity;
    emit dmIdentityChanged();
}

void ClientSession::replaceDmMasterKey(const QByteArray& masterKey) {
    scrub(dmMasterKey_);
    dmMasterKey_ = QByteArray(masterKey.constData(), masterKey.size());
}

QList<model::Message> ClientSession::ephemeralMessages(const QString& peerUserId) const {
    return ephemeralMessageCache_.value(peerUserId);
}

void ClientSession::appendEphemeralMessage(const QString& peerUserId, const model::Message& message) {
    QList<model::Message>& held = ephemeralMessageCache_[peerUserId];
    held.push_back(message);

    // Placed among the saved history by when it came, not by the sender's clock.
    if (held.last().arrivedAtMs() == 0) held.last().setArrivedAtMs(QDateTime::currentMSecsSinceEpoch());

    // Bounded, as saved history is: a peer writing without end does not grow
    // memory, nor the scans over it, without end. The oldest go first.
    if (held.size() > kMaxEphemeralMessages) held.remove(0, held.size() - kMaxEphemeralMessages);
}

void ClientSession::updateEphemeralMessage(const QString& peerUserId, const QString& messageId,
                                            const std::function<void(model::Message&)>& mutator) {
    auto it = ephemeralMessageCache_.find(peerUserId);
    if (it == ephemeralMessageCache_.end()) return;

    for (auto& msg : *it) {
        if (msg.id() == messageId) {
            mutator(msg);
            return;
        }
    }
}

void ClientSession::clearEphemeralMessages(const QString& peerUserId) {
    ephemeralMessageCache_.remove(peerUserId);
}

bool ClientSession::hasPendingOutgoingDmMode(const QString& peerUserId) const {
    return pendingOutgoingDmMode_.contains(peerUserId);
}

bool ClientSession::pendingOutgoingDmMode(const QString& peerUserId) const {
    return pendingOutgoingDmMode_.value(peerUserId, false);
}

void ClientSession::setPendingOutgoingDmMode(const QString& peerUserId, bool ephemeral) {
    pendingOutgoingDmMode_[peerUserId] = ephemeral;
}

bool ClientSession::takePendingOutgoingDmMode(const QString& peerUserId) {
    return pendingOutgoingDmMode_.take(peerUserId);
}

void ClientSession::clearPendingOutgoingDmMode(const QString& peerUserId) {
    pendingOutgoingDmMode_.remove(peerUserId);
}

void ClientSession::setPresenceChoice(model::Presence choice) {
    if (presenceChoice_ == choice) return;
    presenceChoice_ = choice;
    emit presenceChanged();
}

void ClientSession::setAway(bool away) {
    if (away_ == away) return;
    away_ = away;
    emit presenceChanged();
}

void ClientSession::clear() {
    user_             = model::User{};
    authenticated_    = false;
    presenceChoice_   = model::Presence::Online;
    away_             = false;
    limits_.clear();
    currentChannelId_ = 0;
    currentDmPeerId_.clear();
    currentNotebookId_.clear();
    myCalendarOpen_ = false;

    dmAccountId_.clear();
    scrub(dmMasterKey_);
    dmIdentity_.clear();
    dmDeviceId_.clear();
    dmDeviceLinked_ = false;

    ephemeralMessageCache_.clear();
    pendingOutgoingDmMode_.clear();

    roles_.clear();
    channelPermissions_.clear();
    channelTypes_.clear();
    threadParents_.clear();
    rules_ = RulesState{};
    overwrites_.clear();

    emit cleared();
}

} // namespace synapsys::session