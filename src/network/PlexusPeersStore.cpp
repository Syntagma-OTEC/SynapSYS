/**
 * @file PlexusPeersStore.cpp
 * @brief Implementation of PlexusPeersStore.h.
 * @author SashexSRB
 */

#include "PlexusPeersStore.h"
#include "LocalVault.h"
#include "PeerRef.h"

#include "src/utils/TextSanitize.h"
#include "src/shared/UsernamePolicy.h"

#include <sodium.h>

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace synapsys::network {

namespace {
    /** @return A key as the server may write it: base64 or 64 hex digits; empty when it is neither 32 bytes. */
    QByteArray keyOf(const QJsonValue& v) {
        const QString text = v.toString();
        if (text.size() == 64) {
            const QByteArray hex = QByteArray::fromHex(text.toLatin1());
            if (hex.size() == int(crypto_sign_PUBLICKEYBYTES) && QString::fromLatin1(hex.toHex()) == text.toLower()) return hex;
        }
        const auto decoded = QByteArray::fromBase64Encoding(text.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        return decoded && (*decoded).size() == int(crypto_sign_PUBLICKEYBYTES) ? *decoded : QByteArray();
    }

    /** @return @p hash when it is a picture's hash as servers give them (64 lower-case hex digits), else empty. */
    QString pictureHash(const QString& hash) {
        if (hash.size() != 64) return {};
        for (const QChar c : hash)
            if (!((c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'))))
                return {};
        return hash;
    }

    /** @brief The longest display name kept, as on this server. */
    constexpr int kDisplayNameMax = 32;
}

PlexusPeersStore& PlexusPeersStore::instance() {
    static PlexusPeersStore store;
    return store;
}

QList<PlexusPeersStore::Server> PlexusPeersStore::parsePeers(const QJsonArray& servers) {
    QList<Server> out;
    QStringList seen;
    for (const QJsonValue& v : servers) {
        if (out.size() >= kMaxServers) break;
        const QJsonObject o = v.toObject();

        Server s;
        s.key = keyOf(o.value("serverKey"));
        s.fingerprint = peer::fingerprintOf(s.key);
        s.alias = o.value("alias").toString();

        // The key must be the one the fingerprint the operator pinned names.
        if (s.key.isEmpty() || peer::normalFingerprint(o.value("fingerprint").toString()) != s.fingerprint
            || !peer::isAlias(s.alias))
            continue;
        s.tag = peer::tagOfServerKey(s.key);
        if (seen.contains(s.tag)) continue;
        seen << s.tag;

        s.linked = true;
        s.up = o.value("up").toBool(false);
        s.dm = o.value("dm").toBool(false);
        s.friends = s.dm && o.value("friends").toBool(false);
        s.logForked = o.value("logForked").toBool(false);

        // What it says of itself (17g-3): a name to show cleaned, its icon by hash, the largest file it takes.
        s.name = text::serverName(o.value("name").toString().left(4 * text::kServerNameMax));
        s.iconHash = pictureHash(o.value("iconHash").toString());
        s.maxFileMb = std::clamp(o.value("maxFileMb").toInt(0), 0, 100000);

        // What a call with its people can use (17g-4): absent is nothing, as from a server before protocol 63.
        const QJsonObject calls = o.value("calls").toObject();
        s.callHost = calls.value("host").toBool(false);
        s.callRelay = calls.value("relay").toBool(false);
        out << s;
    }
    return out;
}

void PlexusPeersStore::open(const QString& accountId, const QByteArray& masterKey) {
    // What came before the account opened (a PEERS answer) is kept and merged.
    const QHash<QString, Server> before = servers_;
    const bool hadFetch = fetched_;
    const QString was = accountId_;
    if (!was.isEmpty()) close();
    if (masterKey.isEmpty() || pathFor(accountId).isEmpty()) return;

    accountId_ = accountId;
    masterKey_ = QByteArray(masterKey.constData(), masterKey.size());

    const QString path = pathFor(accountId);
    if (QFile::exists(path)) {
        try {
            const QJsonObject envelope = LocalVault::readJson(path);
            QByteArray plain = envelope.contains("cipher") ? LocalVault::open(masterKey_, envelope) : QByteArray();
            const QJsonObject saved = QJsonDocument::fromJson(plain).object();
            sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));

            // Only what is shaped right, no more than the limits.
            for (const QJsonValue& v : saved.value("servers").toArray()) {
                if (servers_.size() >= kMaxServers) break;
                const QJsonObject o = v.toObject();
                Server s;
                s.key = keyOf(o.value("key"));
                s.alias = o.value("alias").toString();
                if (s.key.isEmpty() || !peer::isAlias(s.alias)) continue;
                s.tag = peer::tagOfServerKey(s.key);
                s.fingerprint = peer::fingerprintOf(s.key);
                s.name = text::serverName(o.value("name").toString().left(4 * text::kServerNameMax));
                s.iconHash = pictureHash(o.value("icon").toString());
                if (servers_.contains(s.tag)) continue;
                servers_.insert(s.tag, s);
                order_.append(s.tag);
            }
            for (const QJsonValue& v : saved.value("superseded").toArray()) {
                const QString tag = v.toString();
                if (model::ids::isTag(tag) && !superseded_.contains(tag) && superseded_.size() < kMaxServers) superseded_.append(tag);
            }
            for (const QJsonValue& v : saved.value("names").toArray()) {
                if (names_.size() >= kMaxNames) break;
                const QJsonObject o = v.toObject();
                const QString peerKey = o.value("peer").toString();
                const QString name = o.value("name").toString();
                if (!peer::isRemote(peerKey) || !utils::isValidUsername(name) || names_.contains(peerKey)) continue;
                names_.insert(peerKey, name);
                nameOrder_.append(peerKey);

                const Profile profile{ text::displayName(o.value("displayName").toString().left(4 * kDisplayNameMax), kDisplayNameMax),
                                       pictureHash(o.value("avatar").toString()) };
                if (!profile.displayName.isEmpty() || !profile.avatarHash.isEmpty()) profiles_.insert(peerKey, profile);
            }
        } catch (const std::exception& e) {
            qWarning() << "PlexusPeersStore: could not open the saved state:" << e.what();
        }
    }

    // Heard on this connection before the account opened: the newer word.
    if (was.isEmpty() || was == accountId) {
        for (const Server& s : before) insert(s);
        fetched_ = hadFetch;
    }
    if (!before.isEmpty()) save();

    emit serversChanged();
    emit namesChanged();
}

void PlexusPeersStore::close() {
    accountId_.clear();
    if (!masterKey_.isEmpty()) sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_.clear();
    const bool had = !servers_.isEmpty() || !names_.isEmpty();
    servers_.clear();
    order_.clear();
    names_.clear();
    nameOrder_.clear();
    profiles_.clear();
    superseded_.clear();
    fetched_ = false;
    if (!had) return;

    emit serversChanged();
    emit namesChanged();
}

void PlexusPeersStore::replaceKey(const QByteArray& newKey) {
    if (!isOpen() || newKey.isEmpty()) return;

    sodium_memzero(masterKey_.data(), static_cast<size_t>(masterKey_.size()));
    masterKey_ = QByteArray(newKey.constData(), newKey.size());
}

void PlexusPeersStore::insert(const Server& s) {
    if (!model::ids::isTag(s.tag) || s.key.isEmpty()) return;

    const bool known = servers_.contains(s.tag);
    servers_.insert(s.tag, s);
    order_.removeAll(s.tag);
    order_.append(s.tag);
    if (known) return;

    // The oldest server no longer linked goes first; a linked one is never pushed out.
    while (servers_.size() > kMaxServers) {
        const auto victim = std::find_if(order_.begin(), order_.end(), [this](const QString& t) { return !servers_.value(t).linked; });
        if (victim == order_.end()) break;
        servers_.remove(*victim);
        order_.erase(victim);
    }
}

void PlexusPeersStore::applyPeers(const QList<Server>& linked) {
    // A linked alias now under another key: the old key's people are told once, in their conversations.
    QList<QPair<QString, QString>> changed;
    for (const Server& s : linked)
        for (const Server& old : std::as_const(servers_))
            if (old.alias == s.alias && old.tag != s.tag && !superseded_.contains(old.tag)) changed.append({ old.tag, s.alias });
    for (const auto& [oldTag, alias] : changed) {
        superseded_.append(oldTag);
        while (superseded_.size() > kMaxServers) superseded_.removeFirst();
    }

    // A link that is down says maxFileMb 0; the last cap it said while up stays (17g-3): its home server still takes
    // uploads for it then (with the stored peer limit) and queues them with the send.
    QHash<QString, int> lastCap;
    for (const Server& old : std::as_const(servers_))
        if (old.maxFileMb > 0) lastCap.insert(old.tag, old.maxFileMb);

    // Every server known that is not in the answer is not linked any more; its key stays for old conversations.
    for (auto it = servers_.begin(); it != servers_.end(); ++it) {
        it->linked = false;
        it->up = false;
        it->dm = false;
        it->friends = false;
        it->logForked = false;
        it->maxFileMb = 0;
        it->callHost = false;
        it->callRelay = false;
    }
    for (Server s : linked) {
        if (!s.up && s.dm && s.maxFileMb == 0) s.maxFileMb = lastCap.value(s.tag, 0);
        insert(s);
    }
    fetched_ = true;

    save();
    emit serversChanged();
    for (const auto& [oldTag, alias] : changed) emit serverKeyChanged(oldTag, alias);
}

std::optional<PlexusPeersStore::Server> PlexusPeersStore::byTag(const QString& tag) const {
    const auto it = servers_.constFind(tag);
    if (it == servers_.constEnd()) return std::nullopt;
    return *it;
}

std::optional<PlexusPeersStore::Server> PlexusPeersStore::byFingerprint(const QString& fingerprint) const {
    const QString hex = peer::normalFingerprint(fingerprint);
    if (hex.isEmpty()) return std::nullopt;
    for (const Server& s : servers_)
        if (s.fingerprint == hex) return s;
    return std::nullopt;
}

std::optional<PlexusPeersStore::Server> PlexusPeersStore::byAlias(const QString& alias) const {
    const QString wanted = alias.toLower();
    for (const Server& s : servers_)
        if (s.linked && s.alias == wanted) return s;
    return std::nullopt;
}

QList<PlexusPeersStore::Server> PlexusPeersStore::linked() const {
    QList<Server> out;
    for (const Server& s : servers_)
        if (s.linked) out << s;
    std::sort(out.begin(), out.end(), [](const Server& a, const Server& b) { return a.alias < b.alias; });
    return out;
}

QByteArray PlexusPeersStore::keyOfTag(const QString& tag) const {
    return servers_.value(tag).key;
}

void PlexusPeersStore::noteName(const QString& peerKey, const QString& name) {
    if (!peer::isRemote(peerKey) || !utils::isValidUsername(name) || names_.value(peerKey) == name) return;

    if (!names_.contains(peerKey)) nameOrder_.append(peerKey);
    names_.insert(peerKey, name);
    while (nameOrder_.size() > kMaxNames) {
        const QString gone = nameOrder_.takeFirst();
        names_.remove(gone);
        profiles_.remove(gone);
    }

    save();
    emit namesChanged();
}

void PlexusPeersStore::noteProfile(const QString& peerKey, const QString& username, const QString& displayName,
                                   const QString& avatarHash) {
    if (!peer::isRemote(peerKey) || !utils::isValidUsername(username)) return;

    // Cleaned again here: whoever calls, nothing that breaks a line or hides is kept or shown.
    const Profile profile{ text::displayName(displayName.left(4 * kDisplayNameMax), kDisplayNameMax), pictureHash(avatarHash) };
    const Profile before = profiles_.value(peerKey);
    const bool nameChanged = names_.value(peerKey) != username;
    if (!nameChanged && before.displayName == profile.displayName && before.avatarHash == profile.avatarHash) return;

    // The name first (it makes room within kMaxNames), then the profile beside it.
    if (nameChanged) {
        if (!names_.contains(peerKey)) nameOrder_.append(peerKey);
        names_.insert(peerKey, username);
        while (nameOrder_.size() > kMaxNames) {
            const QString gone = nameOrder_.takeFirst();
            names_.remove(gone);
            profiles_.remove(gone);
        }
    }
    if (profile.displayName.isEmpty() && profile.avatarHash.isEmpty()) profiles_.remove(peerKey);
    else profiles_.insert(peerKey, profile);

    save();
    emit namesChanged();
}

void PlexusPeersStore::forgetProfile(const QString& peerKey) {
    if (profiles_.remove(peerKey) == 0) return;

    save();
    emit namesChanged();
}

QString PlexusPeersStore::shownName(const QString& peerKey) const {
    if (!peer::isRemote(peerKey)) return {};
    const QString tag = peer::tagOf(peerKey);
    const QString shown = peer::shown(names_.value(peerKey), peer::userIdOf(peerKey), servers_.value(tag).alias);

    // With the old key of a server that took a new one: said, so it is never taken for the new conversation.
    if (!superseded_.contains(tag)) return shown;
    return QCoreApplication::translate("PlexusPeersStore", "label.oldServerKey").arg(shown);
}

void PlexusPeersStore::save() const {
    if (!isOpen()) return;

    QJsonArray servers;
    for (const QString& tag : order_) {
        const Server s = servers_.value(tag);
        QJsonObject o{ { "key", QString::fromLatin1(s.key.toBase64()) }, { "alias", s.alias } };
        if (!s.name.isEmpty()) o["name"] = s.name;
        if (!s.iconHash.isEmpty()) o["icon"] = s.iconHash;
        servers.append(o);
    }
    QJsonArray names;
    for (const QString& peerKey : nameOrder_) {
        QJsonObject o{ { "peer", peerKey }, { "name", names_.value(peerKey) } };
        const Profile profile = profiles_.value(peerKey);
        if (!profile.displayName.isEmpty()) o["displayName"] = profile.displayName;
        if (!profile.avatarHash.isEmpty()) o["avatar"] = profile.avatarHash;
        names.append(o);
    }

    // Losing a save costs a name shown as a number until the server says it again, never a message.
    try {
        QByteArray plain = QJsonDocument(QJsonObject{ { "servers", servers }, { "names", names },
                                                      { "superseded", QJsonArray::fromStringList(superseded_) } })
                               .toJson(QJsonDocument::Compact);
        const QJsonObject envelope = LocalVault::seal(masterKey_, plain);
        sodium_memzero(plain.data(), static_cast<size_t>(plain.size()));
        LocalVault::writeJsonAtomically(pathFor(accountId_), envelope);
    } catch (const std::exception& e) {
        qWarning() << "PlexusPeersStore: could not save:" << e.what();
    }
}

QString PlexusPeersStore::pathFor(const QString& accountId) {
    return LocalVault::accountFile(QStringLiteral("plexus_peers_"), accountId);
}

}
