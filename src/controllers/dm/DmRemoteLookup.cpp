#include "DmRemoteLookup.h"
#include "DmSessionController.h"

#include <QDebug>
#include <QTimer>

#include "src/session/ClientSession.h"
#include "src/network/SocketManager.h"
#include "src/crypto/ContactLink.h"
#include "src/store/KeyLogStore.h"
#include "src/store/PlexusPeersStore.h"
#include "src/controllers/plexus/PlexusUi.h"

namespace synapsys::controller {

void DmRemoteLookup::findForLink(const QString& name, const QString& alias, const QByteArray& identityFp, const QByteArray& serverFp) {
    if (identityFp.size() != network::ContactLink::kFingerprintBytes || serverFp.size() != network::ContactLink::kFingerprintBytes) {
        emit linkChecked(name, alias, int(network::contact::RemoteLinkOutcome::Failed), QString(), {}, {});
        return;
    }
    ask(name, alias, identityFp, serverFp);
}

void DmRemoteLookup::findForFriend(const QString& name, const QString& alias, const QByteArray& linkFp) {
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    if (!server || owner_.session_->dmAccountId().isEmpty()) {
        emit friendDone(name, alias, QString(), int(dmwire::Lookup::Status::NotLinked));
        return;
    }
    const QString key = keyOf(server->tag, name);
    friends_.insert(key);
    while (friends_.size() > 16) friends_.erase(friends_.begin());
    QHash<QString, QByteArray>& pins = owner_.friendPins_;
    if (!linkFp.isEmpty()) pins.insert(key, linkFp);
    else pins.remove(key);
    while (pins.size() > 64) pins.erase(pins.begin());
    ask(name, alias, QByteArray(), QByteArray());
}

void DmRemoteLookup::ask(const QString& name, const QString& alias, const QByteArray& linkIdentityFp, const QByteArray& linkServerFp) {
    const QString address = network::peer::shown(name, QString(), alias);
    if (owner_.session_->dmAccountId().isEmpty()) return;
    const bool forLink = !linkIdentityFp.isEmpty();

    // A server this one does not link with (or no longer): said at once, nothing asked. Right after the start the
    // linked servers may not have been fetched yet: waited for, 10 s at most.
    const auto server = network::PlexusPeersStore::instance().byAlias(alias);
    // A link's lookup goes only to the server its server part names.
    if (forLink && (!server || !network::contact::serverPartIs(linkServerFp, server->fingerprint))) {
        emit linkChecked(name, alias, int(network::contact::RemoteLinkOutcome::Failed), QString(), {}, {});
        return;
    }
    if (!server && !network::PlexusPeersStore::instance().fetched()) {
        if (waiting_.size() < 16) waiting_.append(Asked{ name, alias, QByteArray(), QByteArray(), QString(), 0 });
        owner_.socketManager_->sendPlexusDmFrame(MAGIC_PLEXUS_PEERS_FETCH, QJsonObject());
        const quint64 round = ++waitRound_;
        QTimer::singleShot(10000, this, [this, round] {
            if (waitRound_ == round) flushWaiting(true);
        });
        return;
    }
    if (!server) {
        emit done(address, dmwire::Lookup::Status::NotLinked);
        return;
    }

    // Asked once at a time per name; a few at most (the server limits them too). A link's lookup in its own map.
    const QString key = keyOf(server->tag, name);
    QHash<QString, Asked>& asking = forLink ? links_ : typed_;
    if (!asking.contains(key) && asking.size() >= 16) asking.erase(asking.begin());
    asking.insert(key, Asked{ name, server->alias, linkIdentityFp, linkServerFp, server->tag, ++seq_ });

    const auto held = network::KeyLogStore::instance().remoteHead(server->key);
    const QJsonObject body{ { "server", server->fingerprint },
                            { "name", name },
                            { "knownSize", static_cast<double>(held ? held->size : 0) } };
    if (!owner_.socketManager_->sendPlexusDmFrame(MAGIC_PLEXUS_DM_LOOKUP, body)) {
        asking.remove(key);
        if (forLink) emit linkChecked(name, server->alias, int(network::contact::RemoteLinkOutcome::Failed), QString(), {}, {});
        else if (friends_.remove(key)) emit friendDone(name, server->alias, QString(), int(dmwire::Lookup::Status::Unreachable));
        else emit done(address, dmwire::Lookup::Status::Unreachable);
    }
}

void DmRemoteLookup::flushWaiting(bool timedOut) {
    ++waitRound_;
    const QList<Asked> waiting = std::exchange(waiting_, {});
    for (const Asked& l : waiting) {
        if (timedOut && !network::PlexusPeersStore::instance().fetched())
            emit done(network::peer::shown(l.name, QString(), l.alias), dmwire::Lookup::Status::NotLinked);
        else
            find(l.name, l.alias);
    }
}

void DmRemoteLookup::onAnswered(const QJsonObject& obj) {
    const dmwire::Lookup l = dmwire::parseLookup(obj);
    const auto server = network::PlexusPeersStore::instance().byFingerprint(l.fingerprint);

    // Only an answer to a lookup asked: by its server and the name, as typed (case aside). A typed lookup and a link's
    // of the same name on the same server: the older one takes it (the server answers in order).
    QString key = server ? keyOf(server->tag, l.name) : QString();
    const auto typedSeq = typed_.contains(key) ? std::optional<quint64>(typed_.value(key).seq) : std::nullopt;
    const auto linkSeq = links_.contains(key) ? std::optional<quint64>(links_.value(key).seq) : std::nullopt;
    const plexusui::LookupOwner owner = plexusui::lookupOwner(typedSeq, linkSeq);

    // A contact link's lookup: checked against the link before anything is set up. Never by name alone.
    if (owner == plexusui::LookupOwner::Link) {
        answerLink(links_.take(key), l);
        return;
    }
    if (owner == plexusui::LookupOwner::None) {
        // NOT_LINKED before any server was named: the one typed lookup of that name, whichever server it went to.
        key.clear();
        for (auto it = typed_.constBegin(); it != typed_.constEnd(); ++it)
            if (!server && it->name.compare(l.name, Qt::CaseInsensitive) == 0) key = it.key();
        if (key.isEmpty()) {
            qWarning() << "Plexus: a lookup answer nothing was asked for; ignored";
            return;
        }
    }
    const Asked asked = typed_.take(key);
    const QString address = network::peer::shown(asked.name, QString(), asked.alias);

    // A friend request's lookup: set up quietly (no row, nothing opened), or said as it ended; never an address
    // kept for nobody.
    if (friends_.remove(key)) {
        const QByteArray pin = owner_.friendPins_.take(key);
        if (l.status == dmwire::Lookup::Status::Found && l.bundle) {
            // A contact link's keys: the ones found must be its, or nothing is pinned or set up.
            if (!pin.isEmpty() && !network::contact::identityMatches(pin, l.bundle->dhPublicKey, l.bundle->signPublicKey)) {
                qWarning() << "Plexus: the keys" << asked.alias << "hands out for a friend request are not the contact link's";
                emit friendDone(asked.name, asked.alias, QString(), kFriendKeyMismatch);
                return;
            }
            owner_.setUpRemote(*l.bundle, true);
            return;
        }
        emit friendDone(asked.name, asked.alias, QString(),
                        int(l.status == dmwire::Lookup::Status::Found ? dmwire::Lookup::Status::Other : l.status));
        return;
    }

    if (l.status == dmwire::Lookup::Status::Found && l.bundle) {
        owner_.setUpRemote(*l.bundle);
        return;
    }

    // Not found opens the same pending conversation a found one does (the client never tells);
    // the others are said.
    if (l.status == dmwire::Lookup::Status::NotFound) {
        owner_.setUpUnanswered(asked.name, asked.alias);
        return;
    }
    qInfo() << "Plexus: a lookup on" << asked.alias << "ended with status" << int(l.status);
    emit done(address, l.status == dmwire::Lookup::Status::Found ? dmwire::Lookup::Status::Other : l.status);
}

void DmRemoteLookup::answerLink(const Asked& asked, const dmwire::Lookup& l) {
    using network::contact::RemoteLinkOutcome;
    const bool found = l.status == dmwire::Lookup::Status::Found && l.bundle;
    if (!found) {
        // Not found, or not asked: no keys to compare, nothing set up. A server that says nothing of a name looks the same.
        const bool none = l.status == dmwire::Lookup::Status::NotFound;
        emit linkChecked(asked.name, asked.alias, int(none ? RemoteLinkOutcome::NoKeys : RemoteLinkOutcome::Failed), QString(), {}, {});
        return;
    }

    // Signed by the linked server whose fingerprint the link names, and proven in its key log: as setUpRemote()
    // checks a found one, but nothing is pinned or stored here.
    const dmwire::Bundle& bundle = *l.bundle;
    const QString peer = bundle.userId;

    // From the server asked, which is the server the link's server part names: anything else is not the link's person.
    const auto server = network::PlexusPeersStore::instance().byTag(asked.tag);
    const bool fromThatServer = network::peer::tagOf(peer) == asked.tag && server
                             && network::contact::serverPartIs(asked.linkServerFp, server->fingerprint);
    if (!fromThatServer) qWarning() << "Plexus: a contact link's answer from" << asked.alias << "names another server; not taken";
    bool verified = fromThatServer && network::peer::isRemote(peer) && !network::peer::isUnanswered(peer);
    if (verified) {
        try {
            DmSessionController::verifyLogged(bundle, owner_.socketManager_->serverKeyOf(peer));
        } catch (const std::exception& e) {
            qWarning() << "Plexus: a contact link's keys from" << asked.alias << "do not verify:" << e.what();
            verified = false;
        }
    }

    const RemoteLinkOutcome outcome = network::contact::remoteLinkOutcome(true, verified, asked.linkIdentityFp,
                                                                          bundle.dhPublicKey, bundle.signPublicKey);
    if (outcome == RemoteLinkOutcome::Match) {
        if (linkBundles_.size() >= 4 && !linkBundles_.contains(peer)) linkBundles_.erase(linkBundles_.begin());
        linkBundles_.insert(peer, bundle);
        network::PlexusPeersStore::instance().noteName(peer, asked.name);
    }
    const bool match = outcome == RemoteLinkOutcome::Match;
    emit linkChecked(asked.name, asked.alias, int(outcome), verified ? peer : QString(),
                     match ? bundle.dhPublicKey : QByteArray(), match ? bundle.signPublicKey : QByteArray());
}

bool DmRemoteLookup::openFromLink(const QString& peer) {
    const auto it = linkBundles_.constFind(peer);
    if (it == linkBundles_.constEnd()) return false;
    const dmwire::Bundle bundle = *it;
    linkBundles_.erase(it);
    owner_.setUpRemote(bundle);
    return true;
}

}
